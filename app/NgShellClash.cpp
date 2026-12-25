// Interference Check of an assembly, in a panel on the right. A switch chooses what is listed: the pairs of parts that run into
// each other (red in the view) or the places where parts touch (green); one by one, or all of them at once. Over everything.
#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgViewer.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>

#include <memory>

namespace cadcat {

void NgShell::close_clash() {
    if (clash_dock_ == nullptr) {
        return;
    }
    if (clash_viewer_ != nullptr) {
        clash_viewer_->clear_clash();
    }
    removeDockWidget(clash_dock_);
    clash_dock_->deleteLater();
    clash_dock_ = nullptr;
    clash_viewer_ = nullptr;
}

void NgShell::open_clash() {
    Doc *doc = active_doc();
    if (doc == nullptr || doc->viewer == nullptr || !doc->document->is_product()) {
        return;
    }
    hold_pictures();
    close_constraint();   // and with it the other panels of the right side
    close_measure();
    close_move();
    close_insert();

    const auto words = [](const char *text) { return QCoreApplication::translate("cadcat", text); };
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    auto *heading = new QLabel(words(QT_TRANSLATE_NOOP("cadcat", "Interference Check")), panel);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    layout->addWidget(heading);
    auto *kinds = new QHBoxLayout;
    auto *clashes = new QRadioButton(words(QT_TRANSLATE_NOOP("cadcat", "Interferences")), panel);
    auto *touching = new QRadioButton(words(QT_TRANSLATE_NOOP("cadcat", "Contacts")), panel);
    clashes->setChecked(true);
    kinds->addWidget(clashes);
    kinds->addWidget(touching);
    kinds->addStretch(1);
    layout->addLayout(kinds);
    auto *summary = new QLabel(panel);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *list = new QListWidget(panel);
    list->setWordWrap(true);
    list->setTextElideMode(Qt::ElideNone);
    layout->addWidget(list, 1);
    auto *all = new QCheckBox(words(QT_TRANSLATE_NOOP("cadcat", "Show all")), panel);
    layout->addWidget(all);
    auto *buttons = new QHBoxLayout;
    auto *again = new QPushButton(words(QT_TRANSLATE_NOOP("cadcat", "Check Again")), panel);
    auto *close = new QPushButton(words(QT_TRANSLATE_NOOP("cadcat", "Close")), panel);
    buttons->addWidget(again);
    buttons->addWidget(close);
    layout->addLayout(buttons);
    panel->setMinimumWidth(230);

    clash_dock_ = new QDockWidget(this);
    clash_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    clash_dock_->setTitleBarWidget(new QWidget(clash_dock_));
    clash_dock_->setWidget(panel);
    clash_viewer_ = doc->viewer;
    addDockWidget(Qt::RightDockWidgetArea, clash_dock_);

    NgViewer *viewer = doc->viewer;
    const auto contacts = std::make_shared<std::vector<NgViewer::Contact>>();
    // What the view shows: every row of the list, or the chosen one.
    const auto show = [viewer, list, all, touching, contacts] {
        const auto shape_of = [viewer, contacts](const QListWidgetItem *item) {
            if (const QVariant k = item->data(Qt::UserRole + 1); k.isValid()) {
                return contacts->at(size_t(k.toInt())).faces;
            }
            const QStringList pair = item->data(Qt::UserRole).toStringList();
            return viewer->clash_shape(pair.at(0), pair.at(1), pair.at(2), pair.at(3));
        };
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        TopoDS_Shape shown;
        if (all->isChecked()) {
            TopoDS_Compound compound;
            BRep_Builder builder;
            builder.MakeCompound(compound);
            for (int row = 0; row < list->count(); ++row) {
                if (const TopoDS_Shape one = shape_of(list->item(row)); !one.IsNull()) {
                    builder.Add(compound, one);
                }
            }
            if (list->count() > 0) {
                shown = compound;
            }
        } else if (const QListWidgetItem *item = list->currentItem()) {
            shown = shape_of(item);
        }
        viewer->show_interference(shown, touching->isChecked());
        QGuiApplication::restoreOverrideCursor();
    };
    const auto run = [doc, viewer, summary, list, touching, contacts, show, words] {
        list->clear();
        contacts->clear();
        viewer->clear_clash();
        summary->setText(words(QT_TRANSLATE_NOOP("cadcat", "Checking...")));
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        try {
            if (touching->isChecked()) {
                *contacts = viewer->find_contacts();
                for (size_t k = 0; k < contacts->size(); ++k) {
                    const NgViewer::Contact &contact = contacts->at(k);
                    auto *item = new QListWidgetItem(QStringLiteral("%1 × %2\n%3 mm²").arg(contact.a, contact.b, QLocale().toString(contact.area, 'f', 1)), list);
                    item->setData(Qt::UserRole + 1, int(k));
                }
                summary->setText(contacts->empty() ? words(QT_TRANSLATE_NOOP("cadcat", "No parts touch."))
                                                   : words(QT_TRANSLATE_NOOP("cadcat", "Contacts found: %1. Click one to see it.")).arg(contacts->size()));
                log_line(QStringLiteral("clash: %1 contact(s)").arg(contacts->size()));
            } else {
                const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                    doc->document->query(R"({"query":"interference","min_volume":0.001})"))).object();
                const QJsonArray pairs = answer.value(QStringLiteral("pairs")).toArray();
                for (const QJsonValue &value : pairs) {
                    const QJsonObject pair = value.toObject();
                    const QJsonArray bodies = pair.value(QStringLiteral("names")).toArray();
                    const QJsonArray places = pair.value(QStringLiteral("occurrence_names")).toArray();
                    const auto name = [&](int k) {
                        const QString place = places.at(k).toString();
                        return place.isEmpty() ? bodies.at(k).toString() : QString(place).replace(QLatin1Char(':'), QLatin1Char('.'));
                    };
                    auto *item = new QListWidgetItem(QStringLiteral("%1 × %2\n%3 mm³").arg(name(0), name(1),
                        QLocale().toString(pair.value(QStringLiteral("volume")).toDouble(), 'f', 3)), list);
                    const QJsonArray paths = pair.value(QStringLiteral("occurrences")).toArray();
                    item->setData(Qt::UserRole, QStringList{pair.value(QStringLiteral("a")).toString(), paths.at(0).toString(),
                                                            pair.value(QStringLiteral("b")).toString(), paths.at(1).toString()});
                }
                summary->setText(pairs.isEmpty() ? words(QT_TRANSLATE_NOOP("cadcat", "No parts run into each other."))
                                                 : words(QT_TRANSLATE_NOOP("cadcat", "Pairs found: %1. Click a pair to see it.")).arg(pairs.size()));
                log_line(QStringLiteral("clash: %1 pair(s) of %2 bodies").arg(pairs.size()).arg(answer.value(QStringLiteral("bodies")).toInt()));
            }
        } catch (const KernelError &error) {
            summary->setText(QString::fromStdString(error.what()));
        }
        QGuiApplication::restoreOverrideCursor();
        show();
    };
    // Choosing one row turns "all" off.
    connect(list, &QListWidget::itemClicked, panel, [all, show] {
        if (all->isChecked()) {
            all->setChecked(false);   // shows the chosen one
        } else {
            show();
        }
    });
    connect(list, &QListWidget::currentRowChanged, panel, [all, show] {
        if (!all->isChecked()) {
            show();
        }
    });
    connect(all, &QCheckBox::toggled, panel, show);
    connect(again, &QPushButton::clicked, panel, run);
    connect(touching, &QRadioButton::toggled, panel, run);   // once for either change of the switch
    connect(close, &QPushButton::clicked, this, [this] { close_clash(); });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), panel), &QShortcut::activated, this, [this] { close_clash(); });
    run();
}

}   // namespace cadcat
