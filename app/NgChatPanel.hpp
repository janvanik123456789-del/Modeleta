// SPDX-License-Identifier: MIT
//
// The chat with a language model, a panel beside the open design. It talks to the connections set up in Options > AI
// (OpenAI-compatible chat completions) and gives the model a few tools; what a tool does is the window's business (Host).
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <functional>

class QComboBox;
class QElapsedTimer;
class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QTimer;
class QToolButton;

namespace cadcat {

class NgChatPanel : public QWidget {
    Q_OBJECT
public:
    struct ToolAnswer {
        QString text;        // what the model reads
        QByteArray picture;  // a PNG the model is shown, if any
        QString file;        // a file that was made: the user gets a link to it
    };
    struct Host {
        // A message is about to go: the design it is about is taken now. Returns its name, empty when none is open.
        std::function<QString()> begin;
        std::function<ToolAnswer(const QString &tool, const QJsonObject &arguments)> run;
        std::function<void()> open_settings;
    };

    explicit NgChatPanel(Host host, QWidget *parent = nullptr);

    // Reads the connections again (the panel is shown, Options were closed).
    void reload();
    // As if the user had typed it and pressed Enter.
    void ask(const QString &text);
    // Whether the panel stands in a window of its own: what its button offers.
    void set_detached(bool detached);

signals:
    void detach_requested();
    void closed();
    void idle();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Connection {
        QString id, name, url, model;
    };

    void send();
    void stop();
    void reset();
    void request();
    void answered(const QJsonObject &message);
    void finish();
    void show_line(const QString &html);
    bool may_send_to(const Connection &connection);
    // One line of the conversation's record, for going through it later: <home>/.modeleta/ai-zaznamy/<started>.jsonl.
    void record(const char *event, QJsonObject what);
    QString record_file_;
    qint64 asked_ = 0;

    Host host_;
    QList<Connection> connections_;
    Connection used_;
    QJsonArray messages_;
    QNetworkAccessManager *network_ = nullptr;
    QNetworkReply *reply_ = nullptr;
    bool busy_ = false;
    int rounds_ = 0;
    int run_ = 0;
    qint64 started_ = 0;

    QToolButton *detach_ = nullptr;
    QComboBox *choice_ = nullptr;
    QTextBrowser *log_ = nullptr;
    QPlainTextEdit *input_ = nullptr;
    QPushButton *send_ = nullptr;
    QLabel *status_ = nullptr;
    QTimer *clock_ = nullptr;
};

} // namespace cadcat
