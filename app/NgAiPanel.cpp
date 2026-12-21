// SPDX-License-Identifier: MIT

#include "NgAiPanel.hpp"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#endif

namespace cadcat {

namespace {

QString tr_ai(const char *text) { return QCoreApplication::translate("cadcat", text); }

QString settings_file() { return QDir::home().filePath(QStringLiteral(".modeleta/ai.json")); }

QString credential_name(const QString &id) { return QStringLiteral("Modeleta/AI/") + id; }

QString stored_key(const QString &id) {
#ifdef Q_OS_WIN
    PCREDENTIALW found = nullptr;
    const std::wstring target = credential_name(id).toStdWString();
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &found)) {
        const QString key = QString::fromUtf8(reinterpret_cast<const char *>(found->CredentialBlob), static_cast<qsizetype>(found->CredentialBlobSize));
        CredFree(found);
        return key;
    }
#else
    Q_UNUSED(id);
#endif
    return QString();
}

bool store_key(const QString &id, const QString &key) {
#ifdef Q_OS_WIN
    std::wstring target = credential_name(id).toStdWString();
    if (key.isEmpty()) {
        return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    }
    QByteArray bytes = key.toUtf8();
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.CredentialBlobSize = static_cast<DWORD>(bytes.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(bytes.data());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&credential, 0);
#else
    Q_UNUSED(id);
    Q_UNUSED(key);
    return false;
#endif
}

// Where what is sent to the address goes.
enum class Place { Computer, Network, Internet };

Place place_of(const QUrl &url) {
    const QString host = url.host().toLower();
    if (host == QLatin1String("localhost") || host.endsWith(QLatin1String(".localhost"))) {
        return Place::Computer;
    }
    const QHostAddress address(host);
    if (!address.isNull()) {
        if (address.isLoopback()) {
            return Place::Computer;
        }
        return address.isPrivateUse() || address.isLinkLocal() ? Place::Network : Place::Internet;
    }
    if (!host.contains(QLatin1Char('.')) || host.endsWith(QLatin1String(".local")) || host.endsWith(QLatin1String(".lan"))) {
        return Place::Network;
    }
    return Place::Internet;
}

QString place_text(const QString &address) {
    const QUrl url(address.trimmed());
    if (!url.isValid() || url.host().isEmpty()) {
        return QString();
    }
    switch (place_of(url)) {
    case Place::Computer:
        return tr_ai("On this computer: nothing leaves it.");
    case Place::Network:
        return url.scheme() == QLatin1String("http") ? tr_ai("In the local network, not encrypted.") : tr_ai("In the local network.");
    case Place::Internet:
        return tr_ai("On the internet: your tasks and data from the designs are sent there.");
    }
    return QString();
}

QString base_of(QString address) {
    address = address.trimmed();
    while (address.endsWith(QLatin1Char('/'))) {
        address.chop(1);
    }
    return address;
}

QNetworkRequest request_for(const QString &address, const QString &key, int timeout_ms) {
    QNetworkRequest request{QUrl(address)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!key.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
    // A redirect would carry the key elsewhere.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(timeout_ms);
    return request;
}

QString mark(bool good, const QString &text) { return (good ? QStringLiteral("✓  ") : QStringLiteral("✗  ")) + text; }

} // namespace

QString ai_connection_key(const QString &id) { return stored_key(id); }

NgAiPanel::NgAiPanel(QWidget *parent) : QWidget(parent) {
    network_ = new QNetworkAccessManager(this);
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(0, 0, 0, 0);

    auto *models = new QGroupBox(tr_ai("Connections to a model"));
    auto *row = new QHBoxLayout(models);
    auto *left = new QVBoxLayout;
    list_ = new QListWidget;
    list_->setFixedWidth(170);
    left->addWidget(list_, 1);
    auto *add = new QPushButton(tr_ai("Add connection"));
    auto *find = new QPushButton(tr_ai("Find automatically"));
    remove_ = new QPushButton(tr_ai("Remove connection"));
    left->addWidget(add);
    left->addWidget(find);
    left->addWidget(remove_);
    found_ = new QLabel;
    found_->setWordWrap(true);
    found_->setFixedWidth(170);
    found_->hide();
    left->addWidget(found_);
    row->addLayout(left);

    detail_ = new QWidget;
    auto *form = new QFormLayout(detail_);
    form->setContentsMargins(6, 0, 0, 0);
    name_ = new QLineEdit;
    form->addRow(tr_ai("Name:"), name_);
    kind_ = new QComboBox;
    kind_->addItem(tr_ai("Service at an address"));
    kind_->addItem(tr_ai("Program on this computer (later)"));
    if (auto *items = qobject_cast<QStandardItemModel *>(kind_->model())) {
        items->item(1)->setEnabled(false);
    }
    form->addRow(tr_ai("Kind:"), kind_);
    url_ = new QLineEdit;
    url_->setPlaceholderText(tr_ai("for example %1").arg(QStringLiteral("http://127.0.0.1:11434/v1")));
    form->addRow(tr_ai("Address:"), url_);
    place_ = new QLabel;
    place_->setWordWrap(true);
    form->addRow(QString(), place_);
    auto *key_row = new QHBoxLayout;
    key_ = new QLineEdit;
    key_->setEchoMode(QLineEdit::Password);
    forget_key_ = new QPushButton(tr_ai("Remove key"));
    key_row->addWidget(key_, 1);
    key_row->addWidget(forget_key_);
    form->addRow(tr_ai("Key:"), key_row);
    model_ = new QComboBox;
    model_->setEditable(true);
    model_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    form->addRow(tr_ai("Model:"), model_);
    auto *buttons = new QHBoxLayout;
    test_ = new QPushButton(tr_ai("Test"));
    make_default_ = new QPushButton(tr_ai("Use as default"));
    buttons->addWidget(test_);
    buttons->addWidget(make_default_);
    buttons->addStretch();
    form->addRow(QString(), buttons);
    result_ = new QLabel;
    result_->setWordWrap(true);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(QString(), result_);
    row->addWidget(detail_, 1);
    top->addWidget(models);

    auto *may = new QGroupBox(tr_ai("What AI may do without asking"));
    auto *may_column = new QVBoxLayout(may);
    auto *read = new QCheckBox(tr_ai("Read the open model and measure"));
    read->setChecked(true);
    read->setEnabled(false);
    drawings_ = new QCheckBox(tr_ai("Make drawings"));
    edit_ = new QCheckBox(tr_ai("Change the model (also its material and properties)"));
    save_files_ = new QCheckBox(tr_ai("Save designs and write other files"));
    may_column->addWidget(read);
    may_column->addWidget(drawings_);
    may_column->addWidget(edit_);
    may_column->addWidget(save_files_);
    top->addWidget(may);

    auto *outside = new QGroupBox(tr_ai("Access from outside"));
    auto *outside_column = new QVBoxLayout(outside);
    external_ = new QCheckBox(tr_ai("Another AI program may control Modeleta (MCP)"));
    outside_column->addWidget(external_);
    auto *folder_row = new QHBoxLayout;
    folder_ = new QLineEdit;
    folder_->setPlaceholderText(tr_ai("The folder it may work in"));
    auto *browse = new QPushButton(tr_ai("Choose folder"));
    auto *copy = new QPushButton(tr_ai("Copy configuration"));
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(browse);
    folder_row->addWidget(copy);
    outside_column->addLayout(folder_row);
    top->addWidget(outside);
    top->addStretch();

    connect(list_, &QListWidget::currentRowChanged, this, [this](int at) {
        if (loading_) {
            return;
        }
        keep_shown();
        shown_ = at;
        show_connection();
    });
    connect(add, &QPushButton::clicked, this, [this] { add_connection(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove_connection(); });
    connect(find, &QPushButton::clicked, this, [this] { find_automatically(); });
    connect(test_, &QPushButton::clicked, this, [this] { run_test(); });
    connect(make_default_, &QPushButton::clicked, this, [this] {
        keep_shown();
        if (shown_ >= 0 && shown_ < connections_.size()) {
            default_id_ = connections_[shown_].id;
            list_connections();
        }
    });
    connect(url_, &QLineEdit::textChanged, this, [this](const QString &text) { place_->setText(place_text(text)); });
    connect(name_, &QLineEdit::editingFinished, this, [this] {
        keep_shown();
        list_connections();
    });
    connect(forget_key_, &QPushButton::clicked, this, [this] {
        if (shown_ >= 0 && shown_ < connections_.size()) {
            connections_[shown_].key.clear();
            connections_[shown_].key_removed = true;
            key_->clear();
            key_->setPlaceholderText(tr_ai("none needed for a local model"));
            forget_key_->setEnabled(false);
        }
    });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr_ai("Choose folder"), folder_->text());
        if (!chosen.isEmpty()) {
            folder_->setText(QDir::toNativeSeparators(chosen));
        }
    });
    connect(copy, &QPushButton::clicked, this, [this] {
        const QString program = QDir::toNativeSeparators(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("modeleta-mcp.exe")));
        const QJsonObject server{{"command", program}, {"args", QJsonArray{QStringLiteral("--workspace"), folder_->text()}}};
        const QJsonObject all{{"mcpServers", QJsonObject{{"modeleta", server}}}};
        QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(all).toJson()));
    });

    load();
}

void NgAiPanel::load() {
    QJsonObject all;
    QFile file(settings_file());
    if (file.open(QIODevice::ReadOnly)) {
        all = QJsonDocument::fromJson(file.readAll()).object();
    }
    connections_.clear();
    deleted_.clear();
    for (const QJsonValue &value : all.value(QStringLiteral("connections")).toArray()) {
        const QJsonObject row = value.toObject();
        Connection connection;
        connection.id = row.value(QStringLiteral("id")).toString();
        connection.name = row.value(QStringLiteral("name")).toString();
        connection.url = row.value(QStringLiteral("url")).toString();
        connection.model = row.value(QStringLiteral("model")).toString();
        if (!connection.id.isEmpty()) {
            connections_.append(connection);
        }
    }
    default_id_ = all.value(QStringLiteral("default")).toString();
    const QJsonObject allowed = all.value(QStringLiteral("permissions")).toObject();
    // Before the page was ever saved nothing is limited, and it shows that.
    drawings_->setChecked(allowed.value(QStringLiteral("drawings")).toBool(true));
    edit_->setChecked(allowed.value(QStringLiteral("edit")).toBool(true));
    save_files_->setChecked(allowed.value(QStringLiteral("save")).toBool(true));
    external_->setChecked(all.value(QStringLiteral("external")).toBool(true));
    folder_->setText(all.value(QStringLiteral("folder")).toString());
    shown_ = connections_.isEmpty() ? -1 : 0;
    list_connections();
    show_connection();
}

void NgAiPanel::list_connections() {
    loading_ = true;
    list_->clear();
    for (const Connection &connection : connections_) {
        QString label = connection.name.isEmpty() ? connection.url : connection.name;
        if (connection.id == default_id_) {
            label += QStringLiteral("\n") + tr_ai("default");
        }
        list_->addItem(label);
    }
    list_->setCurrentRow(shown_);
    loading_ = false;
    make_default_->setEnabled(shown_ >= 0 && shown_ < connections_.size() && connections_[shown_].id != default_id_);
    remove_->setEnabled(shown_ >= 0);
}

void NgAiPanel::show_connection() {
    ++test_run_;
    test_->setEnabled(true);
    result_->clear();
    const bool there = shown_ >= 0 && shown_ < connections_.size();
    detail_->setEnabled(there);
    const Connection connection = there ? connections_[shown_] : Connection();
    name_->setText(connection.name);
    url_->setText(connection.url);
    place_->setText(place_text(connection.url));
    key_->setText(connection.key);
    const bool kept = there && !connection.key_removed && !stored_key(connection.id).isEmpty();
    key_->setPlaceholderText(kept ? tr_ai("saved; type a new one to replace it") : tr_ai("none needed for a local model"));
    forget_key_->setEnabled(kept);
    model_->clear();
    model_->setEditText(connection.model);
    make_default_->setEnabled(there && connection.id != default_id_);
    remove_->setEnabled(there);
}

void NgAiPanel::keep_shown() {
    if (shown_ < 0 || shown_ >= connections_.size()) {
        return;
    }
    Connection &connection = connections_[shown_];
    connection.name = name_->text().trimmed();
    connection.url = base_of(url_->text());
    connection.model = model_->currentText().trimmed();
    connection.key = key_->text().trimmed();
}

void NgAiPanel::add_connection() {
    keep_shown();
    Connection connection;
    connection.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    connection.name = tr_ai("New connection");
    connections_.append(connection);
    if (connections_.size() == 1) {
        default_id_ = connection.id;
    }
    shown_ = static_cast<int>(connections_.size()) - 1;
    list_connections();
    show_connection();
    url_->setFocus();
}

void NgAiPanel::remove_connection() {
    if (shown_ < 0 || shown_ >= connections_.size()) {
        return;
    }
    const QString id = connections_.takeAt(shown_).id;
    deleted_.append(id);
    if (default_id_ == id) {
        default_id_ = connections_.isEmpty() ? QString() : connections_.first().id;
    }
    shown_ = std::min(shown_, static_cast<int>(connections_.size()) - 1);
    list_connections();
    show_connection();
}

void NgAiPanel::find_automatically() {
    keep_shown();
    // Where the usual local servers listen.
    const QList<QPair<int, QString>> usual = {{11434, QStringLiteral("Ollama")}, {1234, QStringLiteral("LM Studio")},
                                              {47831, tr_ai("Local model")},     {8080, tr_ai("Local model")},
                                              {8000, tr_ai("Local model")}};
    auto left = std::make_shared<int>(static_cast<int>(usual.size()));
    auto added = std::make_shared<int>(0);
    found_->setText(tr_ai("Looking..."));
    found_->show();
    for (const auto &[port, name] : usual) {
        const QString base = QStringLiteral("http://127.0.0.1:%1/v1").arg(port);
        QNetworkReply *reply = network_->get(request_for(base + QStringLiteral("/models"), QString(), 2500));
        connect(reply, &QNetworkReply::finished, this, [this, reply, base, name = name, left, added] {
            reply->deleteLater();
            const QJsonArray data = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("data")).toArray();
            bool known = false;
            for (const Connection &connection : connections_) {
                QString other = connection.url;
                other.replace(QLatin1String("//localhost"), QLatin1String("//127.0.0.1"));
                known = known || other == base;
            }
            if (reply->error() == QNetworkReply::NoError && !data.isEmpty() && !known) {
                keep_shown();
                Connection connection;
                connection.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                connection.name = name;
                connection.url = base;
                connection.model = data.first().toObject().value(QStringLiteral("id")).toString();
                connections_.append(connection);
                if (default_id_.isEmpty()) {
                    default_id_ = connection.id;
                }
                ++*added;
            }
            if (--*left == 0) {
                found_->setText(*added > 0 ? tr_ai("Added: %1").arg(*added) : tr_ai("Nothing new found. Is the model's server running?"));
                if (shown_ < 0 && !connections_.isEmpty()) {
                    shown_ = 0;
                    show_connection();
                }
                list_connections();
            }
        });
    }
}

QString NgAiPanel::key_of(const Connection &connection) const {
    if (!connection.key.isEmpty()) {
        return connection.key;
    }
    return connection.key_removed ? QString() : stored_key(connection.id);
}

void NgAiPanel::report() { result_->setText(lines_.join(QLatin1Char('\n'))); }

void NgAiPanel::post(const QJsonObject &body, const std::function<void(int, const QJsonObject &, const QString &)> &then) {
    const Connection &connection = connections_[shown_];
    QNetworkReply *reply = network_->post(request_for(connection.url + QStringLiteral("/chat/completions"), key_of(connection), 180000),
                                          QJsonDocument(body).toJson(QJsonDocument::Compact));
    const int run = test_run_;
    connect(reply, &QNetworkReply::finished, this, [this, reply, run, then] {
        reply->deleteLater();
        if (run != test_run_) {
            return;   // another connection is shown by now
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        then(status, QJsonDocument::fromJson(reply->readAll()).object(), reply->error() == QNetworkReply::NoError ? QString() : reply->errorString());
    });
}

void NgAiPanel::run_test() {
    keep_shown();
    if (shown_ < 0 || shown_ >= connections_.size()) {
        return;
    }
    const Connection connection = connections_[shown_];
    const QUrl url(connection.url);
    if (!url.isValid() || url.host().isEmpty()) {
        result_->setText(mark(false, tr_ai("Enter the address of the service.")));
        emit finished();
        return;
    }
    if (url.scheme() == QLatin1String("http") && place_of(url) == Place::Internet) {
        result_->setText(mark(false, tr_ai("An address on the internet must start with https://.")));
        emit finished();
        return;
    }
    const int run = ++test_run_;
    test_->setEnabled(false);
    lines_ = {tr_ai("Asking the service...")};
    report();
    const auto done = [this] {
        test_->setEnabled(true);
        report();
        emit finished();
    };
    QNetworkReply *reply = network_->get(request_for(connection.url + QStringLiteral("/models"), key_of(connection), 15000));
    connect(reply, &QNetworkReply::finished, this, [this, reply, run, done] {
        reply->deleteLater();
        if (run != test_run_) {
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonArray data = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("data")).toArray();
        if (status == 401 || status == 403) {
            lines_ = {mark(false, tr_ai("The service refused the key."))};
            done();
            return;
        }
        if (reply->error() != QNetworkReply::NoError || data.isEmpty()) {
            lines_ = {mark(false, tr_ai("No answer: %1").arg(reply->error() != QNetworkReply::NoError ? reply->errorString() : tr_ai("the service lists no model")))};
            done();
            return;
        }
        QString chosen = model_->currentText().trimmed();
        {
            const QSignalBlocker block(model_);
            model_->clear();
            for (const QJsonValue &value : data) {
                model_->addItem(value.toObject().value(QStringLiteral("id")).toString());
            }
            if (chosen.isEmpty()) {
                chosen = model_->itemText(0);
            }
            model_->setEditText(chosen);
        }
        connections_[shown_].model = chosen;
        lines_ = {tr_ai("It answers. Trying whether the model can use tools...")};
        report();

        const QJsonObject tool{{"type", "function"},
                               {"function", QJsonObject{{"name", "get_part_size"},
                                                        {"description", "Returns the size of the open part."},
                                                        {"parameters", QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}}}}}};
        const QJsonObject ask{{"model", chosen},
                              {"max_tokens", 2000},
                              {"tools", QJsonArray{tool}},
                              {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "How large is the open part? Use the tool to find out."}}}}};
        auto timer = std::make_shared<QElapsedTimer>();
        timer->start();
        post(ask, [this, chosen, timer, done](int, const QJsonObject &answer, const QString &error) {
            const QJsonObject message = answer.value(QStringLiteral("choices")).toArray().first().toObject().value(QStringLiteral("message")).toObject();
            const bool tools = !message.value(QStringLiteral("tool_calls")).toArray().isEmpty();
            const int tokens = answer.value(QStringLiteral("usage")).toObject().value(QStringLiteral("completion_tokens")).toInt();
            const double seconds = static_cast<double>(timer->elapsed()) / 1000.0;
            lines_ = {mark(true, tokens >= 20 && seconds > 0 ? tr_ai("Answers, about %1 tokens per second").arg(qRound(tokens / seconds)) : tr_ai("Answers"))};
            lines_ << (tools ? mark(true, tr_ai("Can use tools, so it can make drawings"))
                             : mark(false, error.isEmpty() ? tr_ai("Does not use tools, so it cannot make drawings") : tr_ai("Cannot use tools: %1").arg(error)));
            lines_ << tr_ai("Trying whether it sees pictures...");
            report();

            QImage picture(96, 96, QImage::Format_RGB32);
            picture.fill(QColor(230, 20, 20));
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            picture.save(&buffer, "PNG");
            const QJsonArray content{
                QJsonObject{{"type", "text"}, {"text", "What color is this picture? Answer with one English word."}},
                QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", QString::fromLatin1("data:image/png;base64," + png.toBase64())}}}}};
            const QJsonObject look{{"model", chosen}, {"max_tokens", 2000}, {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", content}}}}};
            post(look, [this, done](int, const QJsonObject &seen, const QString &) {
                const QString said = seen.value(QStringLiteral("choices")).toArray().first().toObject().value(QStringLiteral("message")).toObject().value(QStringLiteral("content")).toString();
                const bool sees = said.contains(QLatin1String("red"), Qt::CaseInsensitive);
                lines_.last() = sees ? mark(true, tr_ai("Sees pictures, so it can check a drawing")) : mark(false, tr_ai("Does not see pictures, so it cannot check a drawing"));
                done();
            });
        });
    });
}

QString NgAiPanel::problem() const {
    for (int i = 0; i < connections_.size(); ++i) {
        const QString address = i == shown_ ? base_of(url_->text()) : connections_[i].url;
        const QUrl url(address);
        if (address.isEmpty()) {
            return tr_ai("A connection has no address. Fill it in, or remove the connection.");
        }
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))) {
            return tr_ai("This is not an address of a service: %1").arg(address);
        }
        if (url.scheme() == QLatin1String("http") && place_of(url) == Place::Internet) {
            return tr_ai("An address on the internet must start with https://.");
        }
        if (!url.userInfo().isEmpty()) {
            return tr_ai("Put the key into its field, not into the address.");
        }
    }
    return QString();
}

void NgAiPanel::save() {
    keep_shown();
    QJsonArray rows;
    for (Connection &connection : connections_) {
        if (connection.url.isEmpty()) {
            continue;
        }
        if (!connection.key.isEmpty() || connection.key_removed) {
            store_key(connection.id, connection.key);
            connection.key.clear();
            connection.key_removed = false;
        }
        rows.append(QJsonObject{{"id", connection.id}, {"name", connection.name}, {"url", connection.url}, {"model", connection.model}});
    }
    bool default_kept = false;
    for (const QJsonValue &row : rows) {
        default_kept = default_kept || row.toObject().value(QStringLiteral("id")).toString() == default_id_;
    }
    if (!default_kept) {
        default_id_ = rows.isEmpty() ? QString() : rows.first().toObject().value(QStringLiteral("id")).toString();
    }
    for (const QString &id : deleted_) {
        store_key(id, QString());
    }
    deleted_.clear();
    const QJsonObject all{{"connections", rows},
                          {"default", default_id_},
                          {"permissions", QJsonObject{{"drawings", drawings_->isChecked()}, {"edit", edit_->isChecked()}, {"save", save_files_->isChecked()}}},
                          {"external", external_->isChecked()},
                          {"folder", folder_->text()}};
    QDir::home().mkpath(QStringLiteral(".modeleta"));
    QSaveFile file(settings_file());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(all).toJson());
        file.commit();
    }
}

void NgAiPanel::restore_defaults() {
    // The connections are the user's own and stay; what an assistant may do goes back to the careful choice.
    drawings_->setChecked(true);
    edit_->setChecked(false);
    save_files_->setChecked(false);
    external_->setChecked(true);
}

} // namespace cadcat
