// SPDX-License-Identifier: MIT

#include "NgChatPanel.hpp"

#include "NgAiPanel.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace cadcat {

namespace {

QString tr_ai(const char *text) { return QCoreApplication::translate("cadcat", text); }

constexpr int most_rounds = 30;   // an assembly takes a few calls for each part

QJsonObject tool(const char *name, const char *description, const QJsonObject &properties = {}) {
    return QJsonObject{{"type", "function"},
                       {"function", QJsonObject{{"name", QLatin1String(name)},
                                                {"description", QLatin1String(description)},
                                                {"parameters", QJsonObject{{"type", "object"}, {"properties", properties}}}}}};
}

QJsonArray tools() {
    const auto text = [](const char *description) { return QJsonObject{{"type", "string"}, {"description", QLatin1String(description)}}; };
    return {
        tool("find_commands",
             "Finds the commands of Modeleta's toolbars by words (a name, what it does, a key word such as 'fillet' or 'mirror'). Gives the id, name, description, "
             "key and whether it can run now and how: at once, or by opening a form the user fills in. Use it to tell the user which command does something, "
             "or to find the id for call_command. An empty query lists every command.",
             QJsonObject{{"query", text("Words to look for; empty for all")},
                         {"limit", QJsonObject{{"type", "integer"}, {"description", "At most this many (default 8, at most 40)"}}}}),
        tool("call_command",
             "Starts one command of Modeleta's toolbars, by the id find_commands gave. Only what the user has allowed in Options > AI. A command that opens a form "
             "(Extrude, Fillet ...) only opens it: the user picks the elements and confirms, you cannot fill it in. Commands that ask the user in a window of the "
             "system (Open, Export) are refused.",
             QJsonObject{{"id", text("The command's id as find_commands gives it, for example solid.fillet")}}),
        tool("part_info", "Reads the open design: its file, its bodies and their properties (volume, size, material). Lengths are in millimetres."),
        tool("look_at_part", "Shows you a picture of the 3D view of the open design as the user sees it now."),
        tool("list_parts", "Lists the parts and sub-assemblies of the open assembly, also those inside its sub-assemblies."),
        tool("open_part", "Opens a part of the assembly in a window of its own. From then on the other tools work with that part.",
             QJsonObject{{"part", text("The part's name as list_parts gives it")}}),
        tool("add_drawing",
             "Adds a drawing to the open part and opens it for the user, who can edit it: orthographic views, centre lines and a title block (no dimensions: the user adds those with the dimensioning tools). "
             "Sheet format and scale are chosen automatically. This is the tool for a request to make or add a drawing. Leave out what the user did not give.",
             QJsonObject{{"title", text("Name in the title block")},
                         {"author", text("Who drew it, only if the user said so")},
                         {"number", text("Drawing number, only if the user said so")},
                         {"isometric", QJsonObject{{"type", "boolean"}, {"description", "Add an isometric view"}}}}),
        tool("make_drawing",
             "Exports a drawing of the open design as a PDF file, without adding it to the part. Only when the user asks for a PDF or a file. "
             "Sheet format and scale are chosen automatically. Leave out what the user did not give.",
             QJsonObject{{"title", text("Name in the title block")},
                         {"author", text("Who drew it, only if the user said so")},
                         {"number", text("Drawing number, only if the user said so")},
                         {"isometric", QJsonObject{{"type", "boolean"}, {"description", "Add an isometric view"}}}}),
    };
}

QString describe(const QString &name) {
    if (name == QLatin1String("find_commands")) {
        return tr_ai("Looking for a command");
    }
    if (name == QLatin1String("call_command")) {
        return tr_ai("Starting a command");
    }
    if (name == QLatin1String("part_info")) {
        return tr_ai("Reading the part");
    }
    if (name == QLatin1String("look_at_part")) {
        return tr_ai("Looking at the 3D view");
    }
    if (name == QLatin1String("make_drawing")) {
        return tr_ai("Making the PDF");
    }
    if (name == QLatin1String("add_drawing")) {
        return tr_ai("Making the drawing");
    }
    if (name == QLatin1String("list_parts")) {
        return tr_ai("Reading the parts of the assembly");
    }
    if (name == QLatin1String("open_part")) {
        return tr_ai("Opening the part");
    }
    return name;
}

bool stays_here(const QUrl &url) {
    const QString host = url.host().toLower();
    return host == QLatin1String("localhost") || host == QLatin1String("::1") || host.startsWith(QLatin1String("127.")) || host.startsWith(QLatin1String("10."))
           || host.startsWith(QLatin1String("192.168.")) || !host.contains(QLatin1Char('.')) || host.endsWith(QLatin1String(".local")) || host.endsWith(QLatin1String(".lan"));
}

} // namespace

NgChatPanel::NgChatPanel(Host host, QWidget *parent) : QWidget(parent), host_(std::move(host)) {
    network_ = new QNetworkAccessManager(this);
    setMinimumWidth(300);
    auto *column = new QVBoxLayout(this);
    auto *head = new QHBoxLayout;
    choice_ = new QComboBox;
    head->addWidget(choice_, 1);
    auto *fresh = new QToolButton;
    fresh->setText(QStringLiteral("+"));
    fresh->setToolTip(tr_ai("New conversation"));
    auto *settings = new QToolButton;
    settings->setText(QStringLiteral("…"));
    settings->setToolTip(tr_ai("AI settings"));
    detach_ = new QToolButton;
    set_detached(false);
    connect(detach_, &QToolButton::clicked, this, &NgChatPanel::detach_requested);
    auto *close = new QToolButton;
    close->setText(QStringLiteral("✕"));
    close->setToolTip(tr_ai("Close"));
    head->addWidget(fresh);
    head->addWidget(settings);
    head->addWidget(detach_);
    head->addWidget(close);
    column->addLayout(head);

    log_ = new QTextBrowser;
    log_->setOpenLinks(false);
    column->addWidget(log_, 1);
    status_ = new QLabel;
    status_->setWordWrap(true);
    column->addWidget(status_);
    input_ = new QPlainTextEdit;
    input_->setPlaceholderText(tr_ai("Make a drawing of this part..."));
    input_->setFixedHeight(76);
    input_->installEventFilter(this);
    column->addWidget(input_);
    send_ = new QPushButton(tr_ai("Send"));
    column->addWidget(send_);

    clock_ = new QTimer(this);
    clock_->setInterval(500);
    connect(clock_, &QTimer::timeout, this, [this] {
        status_->setText(tr_ai("The model is working... %1 s").arg((QDateTime::currentMSecsSinceEpoch() - started_) / 1000));
    });
    connect(send_, &QPushButton::clicked, this, [this] {
        if (busy_) {
            stop();
        } else {
            send();
        }
    });
    connect(fresh, &QToolButton::clicked, this, [this] { reset(); });
    connect(settings, &QToolButton::clicked, this, [this] {
        if (host_.open_settings) {
            host_.open_settings();
        }
        reload();
    });
    connect(close, &QToolButton::clicked, this, &NgChatPanel::closed);
    connect(choice_, &QComboBox::activated, this, [this] { reset(); });
    connect(log_, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
        // Only the files the program made itself are linked, and only those open.
        if (url.isLocalFile() && url.toLocalFile().endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive)) {
            QDesktopServices::openUrl(url);
        }
    });
    reload();
}

void NgChatPanel::set_detached(bool detached) {
    detach_->setText(detached ? QStringLiteral("⇤") : QStringLiteral("⧉"));
    detach_->setToolTip(detached ? tr_ai("Back into Modeleta") : tr_ai("Open in a window of its own"));
}

bool NgChatPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == input_ && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
            if (!busy_) {
                send();
            }
            return true;
        }
    }
    if (event->type() == QEvent::Close && watched != input_) {
        if (auto *window = qobject_cast<QWidget *>(watched)) {
            QSettings().setValue(QStringLiteral("ai/chat_window"), window->saveGeometry());
        }
    }
    return QWidget::eventFilter(watched, event);
}

void NgChatPanel::reload() {
    const QString before = choice_->currentData().toString();
    QJsonObject all;
    QFile file(QDir::home().filePath(QStringLiteral(".modeleta/ai.json")));
    if (file.open(QIODevice::ReadOnly)) {
        all = QJsonDocument::fromJson(file.readAll()).object();
    }
    connections_.clear();
    choice_->clear();
    for (const QJsonValue &value : all.value(QStringLiteral("connections")).toArray()) {
        const QJsonObject row = value.toObject();
        Connection connection{row.value(QStringLiteral("id")).toString(), row.value(QStringLiteral("name")).toString(),
                              row.value(QStringLiteral("url")).toString(), row.value(QStringLiteral("model")).toString()};
        if (!connection.url.isEmpty()) {
            connections_.append(connection);
            choice_->addItem(connection.name.isEmpty() ? connection.url : connection.name, connection.id);
        }
    }
    int at = choice_->findData(before);
    if (at < 0) {
        at = choice_->findData(all.value(QStringLiteral("default")).toString());
    }
    choice_->setCurrentIndex(connections_.isEmpty() ? -1 : std::max(0, at));
    if (!busy_) {
        status_->setText(connections_.isEmpty() ? tr_ai("No connection to a model yet. Set one up with the … button.") : QString());
    }
}

void NgChatPanel::record(const char *event, QJsonObject what) {
    if (record_file_.isEmpty()) {
        QDir folder(qEnvironmentVariable("MODELETA_AI_RECORDS", QDir::home().filePath(QStringLiteral(".modeleta/ai-zaznamy"))));
        if (!folder.mkpath(QStringLiteral("."))) {
            return;
        }
        record_file_ = folder.filePath(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz")) + QStringLiteral(".jsonl"));
    }
    // Neither the key nor pictures are written.
    what.insert(QStringLiteral("event"), QLatin1String(event));
    what.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    QFile file(record_file_);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        file.write(QJsonDocument(what).toJson(QJsonDocument::Compact) + '\n');
    }
}

void NgChatPanel::show_line(const QString &html) {
    log_->append(html);
}

void NgChatPanel::reset() {
    stop();
    messages_ = {};
    log_->clear();
    reload();
}

bool NgChatPanel::may_send_to(const Connection &connection) {
    if (stays_here(QUrl(connection.url))) {
        return true;
    }
    QSettings settings;
    const QString key = QStringLiteral("ai/notice/") + connection.id;
    if (settings.value(key).toString() == connection.url) {
        return true;
    }
    const auto answer = QMessageBox::question(this, tr_ai("Data leaves this computer"),
                                              tr_ai("What you write, data of the open design and pictures of its view will be sent to %1. Continue?").arg(QUrl(connection.url).host()));
    if (answer != QMessageBox::Yes) {
        return false;
    }
    settings.setValue(key, connection.url);
    return true;
}

void NgChatPanel::ask(const QString &text) {
    input_->setPlainText(text);
    send();
}

void NgChatPanel::send() {
    const QString text = input_->toPlainText().trimmed();
    if (text.isEmpty() || busy_) {
        return;
    }
    reload();
    const int at = choice_->currentIndex();
    if (at < 0 || at >= connections_.size()) {
        return;
    }
    used_ = connections_[at];
    if (!may_send_to(used_)) {
        return;
    }
    const QString design = host_.begin();
    if (messages_.isEmpty()) {
        record_file_.clear();
        messages_.append(QJsonObject{{"role", "system"},
                                     {"content", QStringLiteral("You are the assistant inside Modeleta, a CAD viewer with drawing tools for mechanical engineers. "
                                                                "Use the tools to read or look at the open design before you say anything about it; never invent sizes. "
                                                                "Answer briefly, in the language of the user's message. "
                                                                "You cannot change the model. If a tool is refused, tell the user why and do not retry.")}});
    }
    record("user", {{"text", text}, {"design", design}, {"connection", used_.name}, {"url", QUrl(used_.url).toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery)}, {"model", used_.model}});
    const QString context = design.isEmpty() ? QStringLiteral("(No design is open.)") : QStringLiteral("(Open design: %1)").arg(design);
    messages_.append(QJsonObject{{"role", "user"}, {"content", context + QLatin1Char('\n') + text}});
    show_line(QStringLiteral("<p style='margin-top:12px'><b>%1</b></p>").arg(text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>"))));
    input_->clear();
    busy_ = true;
    rounds_ = 0;
    ++run_;
    send_->setText(tr_ai("Stop"));
    choice_->setEnabled(false);
    started_ = QDateTime::currentMSecsSinceEpoch();
    clock_->start();
    request();
}

void NgChatPanel::stop() {
    if (!busy_) {
        return;
    }
    ++run_;
    record("stopped", {});
    if (reply_ != nullptr) {
        reply_->abort();
    }
    // A conversation cut in the middle of its tool calls cannot be continued.
    messages_ = {};
    show_line(QStringLiteral("<p><i>%1</i></p>").arg(tr_ai("Stopped. The next message starts a new conversation.")));
    finish();
}

void NgChatPanel::finish() {
    busy_ = false;
    clock_->stop();
    status_->clear();
    send_->setText(tr_ai("Send"));
    choice_->setEnabled(true);
    emit idle();
}

void NgChatPanel::request() {
    if (++rounds_ > most_rounds) {
        messages_ = {};
        record("error", {{"text", "too many rounds"}, {"rounds", most_rounds}});
        show_line(QStringLiteral("<p><i>%1</i></p>").arg(tr_ai("The model did not come to an end. Try a simpler task.")));
        finish();
        return;
    }
    QNetworkRequest http{QUrl(used_.url + QStringLiteral("/chat/completions"))};
    http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QString key = ai_connection_key(used_.id);
    if (!key.isEmpty()) {
        http.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
    http.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    http.setTransferTimeout(300000);
    QJsonObject body{{"messages", messages_}, {"tools", tools()}, {"max_tokens", 8000}};
    if (!used_.model.isEmpty()) {
        body.insert(QStringLiteral("model"), used_.model);
    }
    asked_ = QDateTime::currentMSecsSinceEpoch();
    reply_ = network_->post(http, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QNetworkReply *reply = reply_;
    const int run = run_;
    connect(reply, &QNetworkReply::finished, this, [this, reply, run] {
        reply->deleteLater();
        if (reply_ == reply) {
            reply_ = nullptr;
        }
        if (run != run_) {
            return;
        }
        const QByteArray bytes = reply->readAll();
        const QJsonObject whole = QJsonDocument::fromJson(bytes).object();
        const QJsonObject choice = whole.value(QStringLiteral("choices")).toArray().first().toObject();
        const QJsonObject message = choice.value(QStringLiteral("message")).toObject();
        if (reply->error() != QNetworkReply::NoError || message.isEmpty()) {
            const QString why = reply->error() != QNetworkReply::NoError ? reply->errorString() + QLatin1Char(' ') + QString::fromUtf8(bytes.left(400)) : QString::fromUtf8(bytes.left(400));
            record("error", {{"text", why}, {"seconds", static_cast<double>(QDateTime::currentMSecsSinceEpoch() - asked_) / 1000.0}});
            messages_ = {};
            show_line(QStringLiteral("<p style='color:#b00020'>%1</p>").arg((tr_ai("The model did not answer:") + QLatin1Char(' ') + why).toHtmlEscaped()));
            finish();
            return;
        }
        record("model", {{"seconds", static_cast<double>(QDateTime::currentMSecsSinceEpoch() - asked_) / 1000.0},
                         {"content", message.value(QStringLiteral("content"))},
                         {"reasoning", message.value(QStringLiteral("reasoning_content"))},
                         {"tool_calls", message.value(QStringLiteral("tool_calls"))},
                         {"finish_reason", choice.value(QStringLiteral("finish_reason"))},
                         {"usage", whole.value(QStringLiteral("usage"))}});
        answered(message);
    });
}

void NgChatPanel::answered(const QJsonObject &message) {
    QJsonObject kept{{"role", "assistant"}, {"content", message.value(QStringLiteral("content")).toString()}};
    const QJsonArray calls = message.value(QStringLiteral("tool_calls")).toArray();
    if (!calls.isEmpty()) {
        kept.insert(QStringLiteral("tool_calls"), calls);
    }
    messages_.append(kept);
    if (calls.isEmpty()) {
        const QString said = message.value(QStringLiteral("content")).toString().trimmed();
        // Shown as Markdown without its HTML: what a model writes is text, not markup of ours.
        QTextDocument formatted;
        formatted.setMarkdown(said, QTextDocument::MarkdownNoHTML);
        show_line(said.isEmpty() ? QStringLiteral("<p><i>%1</i></p>").arg(tr_ai("The model said nothing.")) : formatted.toHtml());
        finish();
        return;
    }
    QList<QByteArray> pictures;
    const int run = run_;
    for (const QJsonValue &value : calls) {
        const QJsonObject call = value.toObject();
        const QJsonObject function = call.value(QStringLiteral("function")).toObject();
        const QString name = function.value(QStringLiteral("name")).toString();
        show_line(QStringLiteral("<p style='color:#777777'>%1</p>").arg(describe(name).toHtmlEscaped()));
        const QJsonObject arguments = QJsonDocument::fromJson(function.value(QStringLiteral("arguments")).toString().toUtf8()).object();
        const qint64 began = QDateTime::currentMSecsSinceEpoch();
        const ToolAnswer answer = host_.run(name, arguments);
        record("tool", {{"name", name}, {"arguments", arguments}, {"result", answer.text}, {"file", answer.file},
                        {"picture_bytes", static_cast<qint64>(answer.picture.size())},
                        {"seconds", static_cast<double>(QDateTime::currentMSecsSinceEpoch() - began) / 1000.0}});
        if (run != run_) {
            return;
        }
        messages_.append(QJsonObject{{"role", "tool"}, {"tool_call_id", call.value(QStringLiteral("id"))}, {"content", answer.text}});
        if (!answer.picture.isEmpty()) {
            pictures.append(answer.picture);
        }
        if (!answer.file.isEmpty()) {
            show_line(QStringLiteral("<p><a href=\"%1\">%2</a></p>").arg(QUrl::fromLocalFile(answer.file).toString(QUrl::FullyEncoded), QFileInfo(answer.file).fileName().toHtmlEscaped()));
        }
    }
    // A tool's answer is text only in this API: its picture follows as a message of its own.
    for (const QByteArray &png : pictures) {
        messages_.append(QJsonObject{{"role", "user"},
                                     {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "The picture from the tool:"}},
                                                            QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", QString::fromLatin1("data:image/png;base64," + png.toBase64())}}}}}}});
    }
    request();
}

} // namespace cadcat
