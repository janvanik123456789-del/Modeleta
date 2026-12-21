// SPDX-License-Identifier: MIT
//
// Options > AI: the connections to language models, what an assistant may do without asking, and whether other programs may
// control Modeleta. Everything is in `.modeleta/ai.json` in the user's folder, where modeleta-mcp and the assistant window read it;
// API keys are in the Windows Credential Manager ("Modeleta/AI/<id>"), never in that file.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;

namespace cadcat {

// The API key kept for a connection, empty without one.
QString ai_connection_key(const QString &id);

class NgAiPanel : public QWidget {
    Q_OBJECT
public:
    explicit NgAiPanel(QWidget *parent = nullptr);

    // Empty when the values can be used, else what is wrong.
    QString problem() const;
    void save();
    void restore_defaults();

    // Tests the connection shown; `finished` is emitted with the report in the panel.
    void run_test();

signals:
    void finished();

private:
    struct Connection {
        QString id, name, url, model;
        QString key;                 // typed in this dialog, not yet kept
        bool key_removed = false;
    };

    void load();
    void list_connections();
    void show_connection();
    void keep_shown();
    void add_connection();
    void remove_connection();
    void find_automatically();
    void report();
    void post(const QJsonObject &body, const std::function<void(int status, const QJsonObject &answer, const QString &error)> &then);
    QString key_of(const Connection &connection) const;

    QList<Connection> connections_;
    QStringList deleted_;
    QString default_id_;
    int shown_ = -1;
    bool loading_ = false;
    int test_run_ = 0;
    QStringList lines_;

    QNetworkAccessManager *network_ = nullptr;
    QListWidget *list_ = nullptr;
    QWidget *detail_ = nullptr;
    QLineEdit *name_ = nullptr;
    QComboBox *kind_ = nullptr;
    QLineEdit *url_ = nullptr;
    QLabel *place_ = nullptr;
    QLineEdit *key_ = nullptr;
    QPushButton *forget_key_ = nullptr;
    QComboBox *model_ = nullptr;
    QPushButton *test_ = nullptr;
    QPushButton *make_default_ = nullptr;
    QPushButton *remove_ = nullptr;
    QLabel *result_ = nullptr;
    QLabel *found_ = nullptr;
    QCheckBox *drawings_ = nullptr;
    QCheckBox *edit_ = nullptr;
    QCheckBox *save_files_ = nullptr;
    QCheckBox *external_ = nullptr;
    QLineEdit *folder_ = nullptr;
};

} // namespace cadcat
