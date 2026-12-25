// SPDX-License-Identifier: MIT
//
// The chat panel in the window, and what its tools do with the open design.

#include "NgShell.hpp"

#include "NgChatPanel.hpp"
#include "NgCommandIndex.hpp"
#include "NgDimensionStyles.hpp"
#include "NgOptionsDialog.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMdiSubWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDebug>
#include <QTimer>
#include <QVBoxLayout>

namespace cadcat {

namespace {

// What Options > AI allows, read at each call so that a change holds at once.
bool allowed(const char *what) {
    QFile file(QDir::home().filePath(QStringLiteral(".modeleta/ai.json")));
    if (!file.open(QIODevice::ReadOnly)) {
        return !file.exists();
    }
    QJsonParseError error{};
    const QJsonDocument settings = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError) {
        return false;
    }
    return settings.object().value(QStringLiteral("permissions")).toObject().value(QLatin1String(what)).toBool(true);
}

// A new file in `folder`: name.pdf, else name_2.pdf, ...
QString new_pdf(const QDir &folder, const QString &name) {
    QString path = folder.filePath(name + QStringLiteral(".pdf"));
    for (int n = 2; QFileInfo::exists(path); ++n) {
        path = folder.filePath(QStringLiteral("%1_%2.pdf").arg(name).arg(n));
    }
    return path;
}

struct PartFile {
    QString name, file;   // file: empty for a component kept inside the assembly's own file
    bool assembly = false;
};

// The components of an assembly, with those of the sub-assemblies it links.
void collect_parts(const NgDocument &assembly, int depth, QList<PartFile> &out) {
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(assembly.query(R"({"query":"components"})"))).object();
    const QString own = QString::fromStdString(assembly.path());
    for (const QJsonValue &value : answer.value(QStringLiteral("components")).toArray()) {
        const QJsonObject component = value.toObject();
        const QString link = component.value(QStringLiteral("link")).toString();
        if (link.isEmpty()) {
            if (!component.value(QStringLiteral("bodies")).toArray().isEmpty()) {
                out.append({component.value(QStringLiteral("name")).toString(), QString(), false});
            }
            continue;
        }
        QString file = link;
        if (QDir::isRelativePath(file) && !own.isEmpty()) {
            file = QFileInfo(own).dir().filePath(file);
        }
        file = QFileInfo(file).absoluteFilePath();
        bool known = false;
        for (const PartFile &part : out) {
            known = known || part.file == file;
        }
        if (known) {
            continue;
        }
        const QString suffix = QFileInfo(file).suffix().toLower();
        const bool sub = suffix == QLatin1String("mlasm") || suffix == QLatin1String("mitproduct");
        out.append({QFileInfo(file).completeBaseName(), file, sub});
        if (sub && depth < 6 && QFileInfo::exists(file)) {
            try {
                collect_parts(*NgDocument::open(file.toStdString()), depth + 1, out);
            } catch (const KernelError &) {
                // listed, but what is in it stays unknown
            }
        }
    }
}

} // namespace

void NgShell::open_chat() {
    if (chat_dock_ == nullptr) {
        NgChatPanel::Host host;
        host.begin = [this] {
            chat_doc_ = active_doc();   // the assistant works on 3D documents
            if (chat_doc_ != nullptr && (chat_doc_->document->is_product() || chat_doc_->context != nullptr)) {
                chat_assembly_ = chat_doc_;
            }
            return chat_doc_ != nullptr ? chat_doc_->base_name : QString();
        };
        host.open_settings = [this] {
            NgOptionsDialog dialog(this);
            dialog.exec();
        };
        host.run = [this](const QString &tool, const QJsonObject &arguments) {
            NgChatPanel::ToolAnswer answer;
            if (tool == QLatin1String("find_commands")) {   // the commands of the toolbars: no design needed
                const int limit = qBound(1, arguments.value(QStringLiteral("limit")).toInt(8), 40);
                answer.text = QString::fromUtf8(QJsonDocument(ng_find_commands(this, arguments.value(QStringLiteral("query")).toString(), limit)).toJson(QJsonDocument::Compact)).left(20000);
                return answer;
            }
            if (tool == QLatin1String("call_command")) {
                answer.text = ng_run_command(this, arguments.value(QStringLiteral("id")).toString().trimmed(), [](const char *what) { return allowed(what); }, nullptr);
                return answer;
            }
            Doc *doc = nullptr;
            for (Doc *open : docs_) {
                if (open == chat_doc_) {
                    doc = open;
                }
            }
            if (doc == nullptr || doc->document == nullptr) {
                answer.text = QStringLiteral("No design is open. Ask the user to open a part or an assembly.");
                return answer;
            }
            const QString file = QString::fromStdString(doc->document->path());
            try {
                if (tool == QLatin1String("list_parts") || tool == QLatin1String("open_part")) {
                    Doc *owner = nullptr;
                    for (Doc *open : docs_) {
                        if (open == chat_assembly_ && (open->document->is_product() || open->context != nullptr)) {
                            owner = open;
                        }
                    }
                    if (owner == nullptr) {
                        answer.text = QStringLiteral("No assembly is open. Ask the user to open one.");
                        return answer;
                    }
                    QList<PartFile> parts;
                    collect_parts(owner->context != nullptr ? *owner->context->document : *owner->document, 0, parts);
                    if (tool == QLatin1String("list_parts")) {
                        QJsonArray rows;
                        for (const PartFile &part : parts) {
                            rows.append(QJsonObject{{"name", part.name}, {"kind", part.assembly ? "sub-assembly" : "part"}, {"has_own_file", !part.file.isEmpty()}});
                        }
                        answer.text = QString::fromUtf8(QJsonDocument(rows).toJson(QJsonDocument::Compact)).left(20000);
                        return answer;
                    }
                    const QString wanted = arguments.value(QStringLiteral("part")).toString().trimmed();
                    QList<PartFile> found;
                    for (const PartFile &part : parts) {
                        if (part.name.compare(wanted, Qt::CaseInsensitive) == 0) {
                            found.append(part);
                        }
                    }
                    if (found.size() != 1) {
                        answer.text = found.isEmpty() ? QStringLiteral("There is no part of that name. Call list_parts for the names.")
                                                      : QStringLiteral("Several parts have that name. Ask the user to open the one they mean.");
                        return answer;
                    }
                    const PartFile part = found.first();
                    if (part.file.isEmpty()) {
                        answer.text = QStringLiteral("This part is kept inside the assembly's file and has no file of its own yet. Opening it would change the assembly, so ask the user to do it: right click on the part in the tree, Open in New Window.");
                        return answer;
                    }
                    if (!QFileInfo::exists(part.file)) {
                        answer.text = QStringLiteral("The part's file is missing: ") + part.file;
                        return answer;
                    }
                    open_component_in_new_window(*owner, QString(), part.name, part.file);
                    for (Doc *open : docs_) {
                        if (QFileInfo(QString::fromStdString(open->document->path())).absoluteFilePath() == part.file) {
                            chat_doc_ = open;
                            answer.text = QStringLiteral("Opened. The other tools now work with %1.").arg(part.name);
                            return answer;
                        }
                    }
                    answer.text = QStringLiteral("The part did not open.");
                    return answer;
                }
                if (tool == QLatin1String("add_drawing")) {
                    if (!allowed("drawings")) {
                        answer.text = QStringLiteral("Refused: the user has not allowed the assistant to make drawings. They can allow it in Options > AI. Do not retry.");
                        return answer;
                    }
                    if (doc->document->is_product() && doc->context == nullptr) {
                        answer.text = QStringLiteral("An assembly is open. Open the part with open_part first, then add the drawing to it.");
                        return answer;
                    }
                    QJsonArray views{QStringLiteral("front"), QStringLiteral("top"), QStringLiteral("right")};
                    if (arguments.value(QStringLiteral("isometric")).toBool()) {
                        views.append(QStringLiteral("iso"));
                    }
                    QString title = arguments.value(QStringLiteral("title")).toString().trimmed();
                    if (title.isEmpty()) {
                        title = QFileInfo(doc->base_name).completeBaseName();
                    }
                    QJsonObject layout{{"auto_sheet", true}, {"template", "iso-cs"}, {"projection", "first_angle"},
                                       {"views", views}, {"dimension_style", current_dimension_style()}, {"title", title}};
                    QString author = arguments.value(QStringLiteral("author")).toString().trimmed();
                    if (author.isEmpty()) {
                        author = QSettings().value(QStringLiteral("drawing/author")).toString();
                    }
                    if (!author.isEmpty()) {
                        layout.insert(QStringLiteral("author"), author);
                    }
                    const QString number = arguments.value(QStringLiteral("number")).toString().trimmed();
                    if (!number.isEmpty()) {
                        layout.insert(QStringLiteral("number"), number);
                    }
                    const QJsonObject command{{"cmd", "add_drawing"}, {"layout", layout}};
                    const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
                    const QString uid = made.value(QStringLiteral("drawing")).toString();
                    if (uid.isEmpty()) {
                        answer.text = QStringLiteral("The drawing was not made: ") + made.value(QStringLiteral("error")).toString();
                        return answer;
                    }
                    refresh_document(*doc, false);
                    open_drawing(*doc, uid);
                    answer.text = QStringLiteral("Done. The drawing is in the part and open in front of the user. It is kept when the user saves the part. Result: ")
                                  + QString::fromUtf8(QJsonDocument(made).toJson(QJsonDocument::Compact)).left(4000);
                    return answer;
                }
                if (tool == QLatin1String("part_info")) {
                    QJsonObject info{{"name", doc->base_name},
                                     {"file", file},
                                     {"assembly", doc->document->is_product()},
                                     {"bodies", QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(R"({"query":"bodies","properties":true})"))).array()}};
                    answer.text = QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Compact)).left(20000);
                } else if (tool == QLatin1String("look_at_part")) {
                    QTemporaryDir folder;
                    const QString picture = folder.filePath(QStringLiteral("view.png"));
                    if (doc->viewer == nullptr || !folder.isValid() || !doc->viewer->dump_to(picture)) {
                        answer.text = QStringLiteral("The 3D view could not be pictured.");
                        return answer;
                    }
                    QFile png(picture);
                    if (png.open(QIODevice::ReadOnly)) {
                        answer.picture = png.readAll();
                    }
                    answer.text = QStringLiteral("The picture follows.");
                } else if (tool == QLatin1String("make_drawing")) {
                    if (!allowed("drawings")) {
                        answer.text = QStringLiteral("Refused: the user has not allowed the assistant to make drawings. They can allow it in Options > AI. Do not retry.");
                        return answer;
                    }
                    QDir home = file.isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)) : QFileInfo(file).dir();
                    const QString sub = QStringLiteral("vykresy");
                    if (!home.mkpath(sub) || !home.cd(sub)) {
                        answer.text = QStringLiteral("The folder for drawings could not be made.");
                        return answer;
                    }
                    QString name = QFileInfo(doc->base_name).completeBaseName();
                    if (name.isEmpty()) {
                        name = QStringLiteral("vykres");
                    }
                    const QString path = new_pdf(home, name);
                    const QSettings settings;
                    QString title = arguments.value(QStringLiteral("title")).toString().trimmed();
                    QJsonArray views{QStringLiteral("front"), QStringLiteral("top"), QStringLiteral("right")};
                    if (arguments.value(QStringLiteral("isometric")).toBool()) {
                        views.append(QStringLiteral("iso"));
                    }
                    QJsonObject command{{"cmd", "export_drawing"}, {"path", path}, {"auto_sheet", true},
                                        {"template", "iso-cs"}, {"projection", "first_angle"}, {"views", views},
                                        {"dimension_style", current_dimension_style()},
                                        {"title", title.isEmpty() ? name : title}};
                    QString author = arguments.value(QStringLiteral("author")).toString().trimmed();
                    if (author.isEmpty()) {
                        author = settings.value(QStringLiteral("drawing/author")).toString();
                    }
                    if (!author.isEmpty()) {
                        command.insert(QStringLiteral("author"), author);
                    }
                    const QString number = arguments.value(QStringLiteral("number")).toString().trimmed();
                    if (!number.isEmpty()) {
                        command.insert(QStringLiteral("number"), number);
                    }
                    const QJsonObject made = QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
                    const QString error = made.value(QStringLiteral("error")).toString();
                    if (!error.isEmpty() || !QFileInfo::exists(path)) {
                        answer.text = QStringLiteral("The drawing was not made: ") + error;
                        return answer;
                    }
                    answer.file = path;
                    answer.text = QStringLiteral("Done. The user sees a link to the file. Result: ") + QString::fromUtf8(QJsonDocument(made).toJson(QJsonDocument::Compact)).left(4000);
                } else {
                    answer.text = QStringLiteral("There is no such tool.");
                }
            } catch (const KernelError &error) {
                answer.text = QStringLiteral("It did not work: ") + QString::fromStdString(error.what());
            }
            return answer;
        };
        chat_panel_ = new NgChatPanel(std::move(host), this);
        chat_dock_ = new QDockWidget(this);
        chat_dock_->setObjectName(QStringLiteral("chat_panel"));
        chat_dock_->setTitleBarWidget(new QWidget(chat_dock_));
        chat_dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        chat_dock_->setWidget(chat_panel_);
        addDockWidget(Qt::RightDockWidgetArea, chat_dock_);
        connect(chat_panel_, &NgChatPanel::closed, this, [this] { close_chat(); });
        connect(chat_panel_, &NgChatPanel::detach_requested, this, [this] { place_chat(chat_window_ == nullptr || chat_panel_->window() != chat_window_); });
        place_chat(QSettings().value(QStringLiteral("ai/chat_detached")).toBool());
        return;
    }
    chat_panel_->reload();
    if (chat_window_ != nullptr && chat_panel_->window() == chat_window_) {
        chat_window_->showNormal();
        chat_window_->raise();
        chat_window_->activateWindow();
    } else {
        chat_dock_->show();
    }
}

void NgShell::place_chat(bool detached) {
    QSettings settings;
    const QString key = QStringLiteral("ai/chat_window");
    if (chat_window_ != nullptr && chat_window_->isVisible()) {
        settings.setValue(key, chat_window_->saveGeometry());
    }
    settings.setValue(QStringLiteral("ai/chat_detached"), detached);
    if (detached) {
        if (chat_window_ == nullptr) {
            chat_window_ = new QWidget(this, Qt::Window);
            chat_window_->setWindowTitle(QStringLiteral("Modeleta AI"));
            auto *column = new QVBoxLayout(chat_window_);
            column->setContentsMargins(0, 0, 0, 0);
            chat_window_->installEventFilter(chat_panel_);
        }
        chat_dock_->hide();
        chat_window_->layout()->addWidget(chat_panel_);
        if (!chat_window_->restoreGeometry(settings.value(key).toByteArray())) {
            chat_window_->resize(420, 640);
        }
        chat_panel_->show();
        chat_window_->show();
        chat_window_->raise();
    } else {
        if (chat_window_ != nullptr) {
            chat_window_->hide();
        }
        chat_dock_->setWidget(chat_panel_);
        chat_panel_->show();
        chat_dock_->show();
    }
    chat_panel_->set_detached(detached);
}

void NgShell::close_chat() {
    if (chat_window_ != nullptr && chat_window_->isVisible()) {
        QSettings().setValue(QStringLiteral("ai/chat_window"), chat_window_->saveGeometry());
        chat_window_->hide();
    }
    if (chat_dock_ != nullptr) {
        chat_dock_->hide();
    }
}

void NgShell::chat_trial(const QString &message, const QString &picture) {
    open_chat();
    // The check leaves the user's choice of place alone.
    const QVariant kept = QSettings().value(QStringLiteral("ai/chat_detached"));
    place_chat(qEnvironmentVariableIsSet("MODELETA_CHAT_DETACHED"));
    QSettings().setValue(QStringLiteral("ai/chat_detached"), kept);
    if (qEnvironmentVariableIsSet("MODELETA_CHAT_DETACHED")) {
        qInfo().noquote() << (QStringLiteral("chat in its own window: %1").arg(chat_panel_->window() == chat_window_ && chat_window_->isWindow()));
    }
    connect(chat_panel_, &NgChatPanel::idle, this, [this, picture] {
        QTimer::singleShot(800, this, [this, picture] {
            chat_panel_->grab().save(picture);
            grab().save(picture + QStringLiteral(".window.png"));
            for (Doc *open : docs_) {   // a check only: the program ends without asking to save
                try {
                    open->document->command(R"({"cmd":"mark_saved"})");
                } catch (const KernelError &) {
                }
            }
            QCoreApplication::exit(0);
        });
    });
    QTimer::singleShot(240000, this, [] { QCoreApplication::exit(3); });
    chat_panel_->ask(message);
}

} // namespace cadcat
