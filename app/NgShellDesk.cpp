// SPDX-License-Identifier: MIT
//
// The classic Desk (File > Desk..., Edit > Links...): the documents the active document points at, how each stands (found
// and loaded, found but not loaded, not found) and the links into them, with the commands that keep them healthy:
// Open, Synchronize, Find (a file that is gone), Replace (point at another file), Break Link. The rules are those of
// The classic "Using the FileDesk Workbench" and "Editing Document Links" (basug_C2), cut down to what CADCAT links have.

#include "NgShell.hpp"

#include "NgBodyCopy.hpp"
#include "NgDocument.hpp"

#include <QCoreApplication>
#include <QBrush>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QCheckBox>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace cadcat {

namespace {

enum DeskRole { TypeRole = Qt::UserRole + 1, PathRole, UidRole2 };

QString absolute(const QString &path) { return QFileInfo(path).absoluteFilePath(); }

} // namespace

QString NgShell::link_status(Doc &, const Doc::ExtLink &link) {
    const QString wanted = absolute(link.path);
    // The source as it stands in the session (its own window, or a part switched to in an assembly's window, with what is
    // not saved yet); else the file as saved (read once, again when it changes), so a source changed and saved elsewhere
    // shows the copy out of date too.
    NgDocument *source = open_document_at(wanted);
    if (source == nullptr && QFile::exists(wanted)) {
        source = read_part(wanted);
    }
    if (source == nullptr) {
        return QFile::exists(wanted) ? QStringLiteral("Document not loaded") : QStringLiteral("Document not found");
    }
    const QString now = reference_stamp(*source, link.ref, link.kind);
    if (now.isEmpty()) {
        return QStringLiteral("Reference not found");
    }
    return now == link.stamp ? QStringLiteral("OK") : QStringLiteral("Not synchronized");
}

bool NgShell::relink(Doc &doc, const QVector<int> &links, const QString &file, QString &error) {
    std::unique_ptr<NgDocument> holder;
    NgDocument *source = source_for(file, holder);
    if (source == nullptr) {
        error = QCoreApplication::translate("cadcat", "%1 cannot be opened").arg(file);
        return false;
    }
    {
        // Pointing the links at another file must not close a circle either.
        const QString back = circle_through(QString::fromStdString(doc.document->path()), file);
        if (!back.isEmpty()) {
            error = QCoreApplication::translate("cadcat", "%1 already points at %2 (links go one way)").arg(QFileInfo(back).fileName(),
                                                                                    QFileInfo(QString::fromStdString(doc.document->path())).fileName());
            return false;
        }
    }
    // The new file has to hold what the links point at (classic CAD: the same internal identity; here: the same body or element).
    QStringList missing;
    for (const int at : links) {
        const Doc::ExtLink &link = doc.ext_links.at(at);
        if (reference_stamp(*source, link.ref, link.kind).isEmpty()) {
            missing.append(link.ref);
        }
    }
    if (!missing.isEmpty()) {
        error = QCoreApplication::translate("cadcat", "%1 holds no %2").arg(QFileInfo(file).fileName(), missing.join(QStringLiteral(", ")));
        return false;
    }
    for (const int at : links) {
        doc.ext_links[at].path = absolute(file);
        doc.ext_links[at].stamp.clear();   // like classic CAD after Replace: the copy has to be synchronized now
    }
    return true;
}

void NgShell::show_desk() {
    Doc *doc = active_doc();
    if (doc == nullptr) {
        hint_->setText(QCoreApplication::translate("cadcat", "Desk: open a document first"));
        return;
    }
    const bool product = doc->document->is_product();
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("cadcat", "Desk"));
    dialog.resize(820, 420);
    auto *layout = new QHBoxLayout(&dialog);
    auto *tree = new QTreeWidget;
    tree->setColumnCount(3);
    tree->setHeaderLabels({QCoreApplication::translate("cadcat", "Document / link"), QCoreApplication::translate("cadcat", "Status"), QCoreApplication::translate("cadcat", "Path")});
    tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(tree, 1);
    auto *buttons = new QVBoxLayout;
    layout->addLayout(buttons);
    const auto button = [&buttons](const QString &text) {
        auto *b = new QPushButton(text);
        buttons->addWidget(b);
        return b;
    };
    QPushButton *open = button(QCoreApplication::translate("cadcat", "Open"));
    QPushButton *synchronize = button(QCoreApplication::translate("cadcat", "Synchronize"));
    QPushButton *find = button(QCoreApplication::translate("cadcat", "Find..."));
    QPushButton *replace = button(QCoreApplication::translate("cadcat", "Replace..."));
    QPushButton *automatic = button(QCoreApplication::translate("cadcat", "Automatic"));   // the link follows its source by itself
    automatic->setCheckable(true);
    automatic->setToolTip(QCoreApplication::translate("cadcat", "Automatic: the copy is brought up to date when the source is saved or the window comes forward. Off: by hand (Synchronize, Update)."));
    QPushButton *isolate = button(QCoreApplication::translate("cadcat", "Break Link"));
    QPushButton *refresh = button(QCoreApplication::translate("cadcat", "Refresh"));
    buttons->addStretch();
    auto *new_automatic = new QCheckBox(QCoreApplication::translate("cadcat", "New links automatic"));
    new_automatic->setChecked(QSettings().value(QStringLiteral("links/automatic"), false).toBool());
    connect(new_automatic, &QCheckBox::toggled, &dialog, [](bool on) { QSettings().setValue(QStringLiteral("links/automatic"), on); });
    buttons->addWidget(new_automatic);
    QPushButton *close = button(QCoreApplication::translate("cadcat", "Close"));
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    const auto document_state = [this](const QString &path) {
        for (Doc *open_doc : docs_) {
            if (absolute(QString::fromStdString(open_doc->document->path())) == absolute(path)) {
                return QStringLiteral("Loaded");
            }
        }
        return QFile::exists(absolute(path)) ? QStringLiteral("Not loaded") : QStringLiteral("Not found");
    };
    // Classic CAD draws a loaded document white, an unloaded one in reverse video and a missing one red.
    const auto style_document = [](QTreeWidgetItem *item, const QString &state) {
        if (state == QLatin1String("Not loaded")) {
            for (int c = 0; c < 3; ++c) {
                item->setBackground(c, QBrush(Qt::black));
                item->setForeground(c, QBrush(Qt::white));
            }
        } else if (state == QLatin1String("Not found")) {
            for (int c = 0; c < 3; ++c) {
                item->setForeground(c, QBrush(QColor(200, 40, 40)));
            }
        }
    };

    const auto fill = [&]() {
        tree->clear();
        auto *root = new QTreeWidgetItem(tree, {doc->base_name, QCoreApplication::translate("cadcat", "Loaded"), QString::fromStdString(doc->document->path())});
        root->setData(0, TypeRole, QStringLiteral("root"));
        QHash<QString, QString> names;   // the copy's feature uid -> its name
        if (!product) {
            try {
                const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"timeline"})"))).object();
                for (const QJsonValue &row : timeline.value(QStringLiteral("features")).toArray()) {
                    names.insert(row.toObject().value(QStringLiteral("uid")).toString(), row.toObject().value(QStringLiteral("name")).toString());
                }
            } catch (const KernelError &) {
            }
            QHash<QString, QTreeWidgetItem *> pointed;
            for (const Doc::ExtLink &link : doc->ext_links) {
                QTreeWidgetItem *&parent = pointed[absolute(link.path)];
                if (parent == nullptr) {
                    const QString state = document_state(link.path);
                    parent = new QTreeWidgetItem(root, {QFileInfo(link.path).fileName(), QCoreApplication::translate("cadcat", state.toUtf8().constData()), absolute(link.path)});
                    parent->setData(0, TypeRole, QStringLiteral("pointed"));
                    parent->setData(0, PathRole, absolute(link.path));
                    style_document(parent, state);
                }
                auto *row = new QTreeWidgetItem(parent, {QStringLiteral("%1  ->  %2").arg(names.value(link.uid, link.uid), link.ref),
                                                         QCoreApplication::translate("cadcat", link_status(*doc, link).toUtf8().constData()) + (link.automatic ? QCoreApplication::translate("cadcat", "  (automatic)") : QString()),
                                                         QString()});
                row->setData(0, TypeRole, QStringLiteral("link"));
                row->setData(0, PathRole, absolute(link.path));
                row->setData(0, UidRole2, link.uid);
            }
        } else if (!doc->document->path().empty()) {
            try {
                const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"components"})"))).object();
                const QDir home = QFileInfo(QString::fromStdString(doc->document->path())).dir();
                QSet<QString> seen;
                for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
                    const QString link = value.toObject().value(QStringLiteral("link")).toString();
                    const QString path = link.isEmpty() ? QString() : absolute(home.filePath(link));
                    if (path.isEmpty() || seen.contains(path)) {
                        continue;
                    }
                    seen.insert(path);
                    const QString state = document_state(path);
                    auto *item = new QTreeWidgetItem(root, {QFileInfo(path).fileName(), state, path});
                    item->setData(0, TypeRole, QStringLiteral("pointed"));
                    item->setData(0, PathRole, path);
                    style_document(item, state);
                }
            } catch (const KernelError &) {
            }
        }
        tree->expandAll();
    };

    const auto selected = [&]() { return tree->currentItem(); };
    const auto type_of = [&]() { return selected() != nullptr ? selected()->data(0, TypeRole).toString() : QString(); };
    const auto links_of = [&](QTreeWidgetItem *item) {   // the links a selected document or link row stands for
        QVector<int> at;
        for (int i = 0; i < doc->ext_links.size(); ++i) {
            const bool match = item->data(0, TypeRole).toString() == QLatin1String("link")
                                   ? doc->ext_links.at(i).uid == item->data(0, UidRole2).toString()
                                   : absolute(doc->ext_links.at(i).path) == item->data(0, PathRole).toString();
            if (match) {
                at.append(i);
            }
        }
        return at;
    };
    const auto update_buttons = [&]() {
        const QString type = type_of();
        const bool pointed = type == QLatin1String("pointed");
        const bool link_row = type == QLatin1String("link");
        const bool exists = selected() != nullptr && QFile::exists(selected()->data(0, PathRole).toString());
        open->setEnabled(pointed && exists);
        synchronize->setEnabled((pointed || link_row) && !product && exists);
        find->setEnabled(pointed && !exists);
        replace->setEnabled((pointed || link_row) && !product);
        isolate->setEnabled(link_row);
        automatic->setEnabled((pointed || link_row) && !product);
        bool all_automatic = selected() != nullptr && !product;
        if (selected() != nullptr) {
            for (const int at : links_of(selected())) {
                all_automatic = all_automatic && doc->ext_links.at(at).automatic;
            }
            all_automatic = all_automatic && !links_of(selected()).isEmpty();
        }
        automatic->setChecked(all_automatic);
    };
    connect(tree, &QTreeWidget::currentItemChanged, &dialog, [&] { update_buttons(); });
    const auto changed = [&]() {
        refresh_document(*doc, false);
        activate_workbench(doc);
        fill();
        update_buttons();
    };
    connect(refresh, &QPushButton::clicked, &dialog, [&] { fill(); update_buttons(); });
    connect(open, &QPushButton::clicked, &dialog, [&] {
        if (selected() != nullptr) {
            openPath(selected()->data(0, PathRole).toString());
            fill();
        }
    });
    connect(synchronize, &QPushButton::clicked, &dialog, [&] {
        if (selected() == nullptr) {
            return;
        }
        int done = 0;
        const QVector<int> at = links_of(selected());
        for (const int i : at) {
            done += synchronize_link(*doc, i) ? 1 : 0;
        }
        hint_->setText(QCoreApplication::translate("cadcat", "%1 of %2 links synchronized").arg(done).arg(at.size()));
        changed();
    });
    const auto point_elsewhere = [&]() {
        if (selected() == nullptr) {
            return;
        }
        const QString file = QFileDialog::getOpenFileName(&dialog, QCoreApplication::translate("cadcat", "File Selection"), QFileInfo(selected()->data(0, PathRole).toString()).absolutePath(),
                                                          QCoreApplication::translate("cadcat", "Modeleta designs (*.mlpart *.mlasm *.mitpart *.mitproduct *.mitcad);;All files (*)"));
        if (file.isEmpty()) {
            return;
        }
        QString error;
        if (!relink(*doc, links_of(selected()), file, error)) {
            QMessageBox::warning(&dialog, QCoreApplication::translate("cadcat", "Replace"), error);
            return;
        }
        hint_->setText(QCoreApplication::translate("cadcat", "The links point at %1 now: Synchronize brings the copies up to date").arg(QFileInfo(file).fileName()));
        changed();
    };
    connect(find, &QPushButton::clicked, &dialog, point_elsewhere);       // a file that is gone: find where it went
    connect(replace, &QPushButton::clicked, &dialog, point_elsewhere);    // a file that is there: point at another one
    connect(automatic, &QPushButton::clicked, &dialog, [&](bool on) {
        if (selected() == nullptr) {
            return;
        }
        for (const int at : links_of(selected())) {
            doc->ext_links[at].automatic = on;
        }
        if (on) {
            auto_synchronize(*doc);   // an automatic link that is out of date follows at once
        }
        changed();
    });
    connect(isolate, &QPushButton::clicked, &dialog, [&] {
        if (selected() == nullptr) {
            return;
        }
        QVector<int> at = links_of(selected());
        std::sort(at.begin(), at.end(), std::greater<int>());
        for (const int i : at) {
            doc->ext_links.removeAt(i);   // the copy stays as a dead solid or element
        }
        changed();
    });
    fill();
    update_buttons();
    dialog.exec();
    update_part_bar();
}

} // namespace cadcat
