// SPDX-License-Identifier: MIT
#pragma once

// CADCAT's stand-in for Mitcad's browser/DocumentHost.hpp: only what the drawing environment (../drawings, taken from Mitcad
// 0.74.0) asks of the program around it.

#include <functional>
#include <string>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include "../framework/NoticeLevel.hpp"

namespace mitcad {

// The model as the drawing reads it. A query the kernel refuses throws (std::exception).
class CommandContext {
public:
  explicit CommandContext(std::function<std::string(const std::string&)> query) : m_query(std::move(query)) {}

  QJsonObject queryObject(const QJsonObject& query) const { return ask(query).object(); }
  QJsonArray queryArray(const QString& name) const { return ask({{QStringLiteral("query"), name}}).array(); }
  QString lengthUnit() const { return QStringLiteral("mm"); }

private:
  QJsonDocument ask(const QJsonObject& query) const {
    return QJsonDocument::fromJson(
        QByteArray::fromStdString(m_query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString())));
  }
  std::function<std::string(const std::string&)> m_query;
};

class DocumentHost {
public:
  virtual ~DocumentHost() = default;

  virtual const CommandContext& model() const = 0;
  // Runs a model command; false, with lastError(), when the kernel refuses it.
  virtual bool runModelCommand(const QJsonObject& command, QJsonObject* result = nullptr) = 0;
  // Several commands as one undo step named `label`.
  virtual bool runModelCommands(const QJsonArray& commands, const QString& label) = 0;
  virtual QString lastError() const = 0;
  virtual bool lastCancelled() const { return false; }
  // The kernel runs on the UI thread: it is never busy when asked.
  virtual bool modelBusy() const { return false; }
  virtual void whenIdle(QObject* context, std::function<void()> call);
  virtual bool canChangeModel(bool /*visibilityOnly*/ = false) const { return true; }
  virtual QString changeBlockedReason() const { return {}; }
  virtual void showStatus(const QString& message, NoticeLevel level) = 0;
  virtual QString projectFolder() const { return {}; }
  using QueryDone = std::function<void(const QJsonObject& answer, bool cancelled, const QString& error)>;
  virtual bool queryInJob(const QString&, const QJsonObject&, QObject*, QueryDone) { return false; }
  virtual QJsonArray selectedModelBodies() const { return {}; }
};

} // namespace mitcad
