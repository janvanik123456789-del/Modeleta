// SPDX-License-Identifier: MIT

#include "NgLog.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMutex>
#include <QShortcutEvent>
#include <QStandardPaths>
#include <QSysInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbghelp.h>
#endif

namespace cadcat {

namespace {

constexpr int kKept = 20;                        // files of earlier runs
constexpr qint64 kLargest = 20 * 1024 * 1024;    // a run writes no more
constexpr int kLongest = 700;                    // characters of one line

QFile *file = nullptr;
QMutex mutex;
QtMessageHandler before = nullptr;

void message(QtMsgType type, const QMessageLogContext &context, const QString &text) {
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) {
        log_line(QStringLiteral("qt: %1").arg(text));
    }
    if (before != nullptr) {
        before(type, context, text);
    }
}

// How a widget is called: its class, and the title of the window it is in.
QString where(const QWidget *widget) {
    const QString title = widget->window()->windowTitle();
    return title.isEmpty() ? QString() : QStringLiteral(" in '%1'").arg(title);
}

QString plain(QString text) {
    return text.remove(QLatin1Char('&')).simplified();
}

class Watch : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        switch (event->type()) {
        case QEvent::MouseButtonRelease: {
            if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) {
                break;
            }
            if (const auto *button = qobject_cast<QAbstractButton *>(watched)) {
                const QString name = !button->text().isEmpty() ? plain(button->text()) : button->toolTip().section(QLatin1Char(':'), 0, 0).simplified();
                log_line(QStringLiteral("button '%1'%2").arg(name, where(button)));
            } else if (const auto *menu = qobject_cast<QMenu *>(watched)) {
                if (const QAction *action = menu->actionAt(static_cast<QMouseEvent *>(event)->position().toPoint())) {
                    log_line(QStringLiteral("menu '%1'").arg(plain(action->text())));
                }
            }
            break;
        }
        case QEvent::KeyPress: {
            const auto *key = static_cast<QKeyEvent *>(event);
            // The keys that act: not what is typed into a field.
            const bool acts = key->key() == Qt::Key_Escape || key->key() == Qt::Key_Delete || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
                              || (key->key() >= Qt::Key_F1 && key->key() <= Qt::Key_F35)
                              || ((key->modifiers() & Qt::ControlModifier) && key->key() >= Qt::Key_A && key->key() <= Qt::Key_Z);
            // (one press travels up through the parents: only its first stop is written)
            if (acts && !key->isAutoRepeat() && key->timestamp() != last_key_) {
                last_key_ = key->timestamp();
                log_line(QStringLiteral("key %1").arg(QKeySequence(key->keyCombination()).toString()));
            }
            break;
        }
        case QEvent::Shortcut:
            log_line(QStringLiteral("shortcut %1").arg(static_cast<QShortcutEvent *>(event)->key().toString()));
            break;
        case QEvent::Show:
        case QEvent::Hide: {
            const auto *dialog = qobject_cast<QDialog *>(watched);
            if (dialog == nullptr || !dialog->isWindow() || event->spontaneous()) {
                break;
            }
            const bool shown = event->type() == QEvent::Show;
            QString line = QStringLiteral("window '%1' %2").arg(dialog->windowTitle(), shown ? QStringLiteral("opened") : QStringLiteral("closed"));
            if (const auto *box = qobject_cast<const QMessageBox *>(dialog); box != nullptr && shown) {
                line += QStringLiteral(": ") + box->text();
            } else if (!shown) {
                line += dialog->result() == QDialog::Accepted ? QStringLiteral(" (accepted)") : QString();
            }
            log_line(line);
            break;
        }
        default:
            break;
        }
        return false;
    }

private:
    quint64 last_key_ = 0;
};

#ifdef Q_OS_WIN
LONG WINAPI write_crash_stack(EXCEPTION_POINTERS *info) {
    QByteArray path = qgetenv("CADCAT_CRASH_LOG");
    if (path.isEmpty()) {
        path = log_path().toLocal8Bit();
    }
    if (path.isEmpty()) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    QFile log(QString::fromLocal8Bit(path));
    if (!log.open(QIODevice::Append | QIODevice::Text)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    log.write(QByteArray("CRASH, code ") + QByteArray::number(qulonglong(info->ExceptionRecord->ExceptionCode), 16) + " at "
              + QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")).toLatin1() + '\n');
    log.flush();
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT context = *info->ContextRecord;
    STACKFRAME64 frame = {};
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    for (int depth = 0; depth < 40; ++depth) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
            break;
        }
        QByteArray line = "  " + QByteArray::number(qulonglong(frame.AddrPC.Offset), 16);
        IMAGEHLP_MODULE64 module = {};
        module.SizeOfStruct = sizeof(module);
        if (SymGetModuleInfo64(process, frame.AddrPC.Offset, &module)) {
            line += QByteArray(" ") + module.ModuleName;
        }
        char buffer[sizeof(SYMBOL_INFO) + 256] = {};
        auto *symbol = reinterpret_cast<SYMBOL_INFO *>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        DWORD64 displacement = 0;
        if (SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol)) {
            line += QByteArray(" ") + symbol->Name;
        }
        IMAGEHLP_LINE64 source = {};
        source.SizeOfStruct = sizeof(source);
        DWORD column = 0;
        if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &column, &source)) {
            line += QByteArray(" (") + source.FileName + ":" + QByteArray::number(qulonglong(source.LineNumber)) + ")";
        }
        log.write(line + '\n');
        log.flush();
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

} // namespace

QString log_folder() {
    const QString named = qEnvironmentVariable("CADCAT_LOG_DIR");
    return !named.isEmpty() ? named : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Modeleta/logs");
}

QString log_path() {
    return file != nullptr ? file->fileName() : QString();
}

void log_start(const QString &version) {
    const QString folder = log_folder();
    if (file != nullptr || !QDir().mkpath(folder)) {
        return;
    }
    // The names sort by the time they were made.
    QStringList earlier = QDir(folder).entryList({QStringLiteral("cadcat-*.log")}, QDir::Files, QDir::Name);
    while (earlier.size() >= kKept) {
        QFile::remove(folder + QLatin1Char('/') + earlier.takeFirst());
    }
    auto *made = new QFile(QStringLiteral("%1/cadcat-%2-%3.log")
                               .arg(folder, QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")))
                               .arg(QCoreApplication::applicationPid()));
    if (!made->open(QIODevice::WriteOnly | QIODevice::Text)) {
        delete made;
        return;
    }
    file = made;
    log_line(QStringLiteral("Modeleta %1, %2, %3").arg(version, QSysInfo::prettyProductName(),
                                                     QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"))));
}

void log_line(const QString &line) {
    const QMutexLocker lock(&mutex);
    if (file == nullptr || file->size() > kLargest) {
        return;
    }
    QString text = line;
    text.replace(QLatin1Char('\n'), QStringLiteral(" | "));
    if (text.size() > kLongest) {
        text = text.left(kLongest) + QStringLiteral(" ...");
    }
    file->write((QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")) + QLatin1Char(' ') + text + QLatin1Char('\n')).toUtf8());
    file->flush();   // a crash must not take the last lines with it
}

void log_watch(QApplication &application) {
    application.installEventFilter(new Watch(&application));
    before = qInstallMessageHandler(message);
}

void log_crashes() {
#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(write_crash_stack);
#endif
}

} // namespace cadcat
