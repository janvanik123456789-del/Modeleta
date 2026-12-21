// SPDX-License-Identifier: MIT
//
// The running log (NgLog.hpp) without a window: ctest `log.file`. Old files are dropped, lines are written at once and cut,
// and a crash - of this program started once more with "crash" - leaves its stack.

#include "NgLog.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace cadcat;

namespace {

int failures = 0;

void check(bool good, const char *what) {
    if (!good) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

QString read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (application.arguments().contains(QStringLiteral("crash"))) {
        log_crashes();
        log_start(QStringLiteral("test"));
        log_line(QStringLiteral("before the crash"));
#ifdef Q_OS_WIN
        SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
#endif
        volatile int *nothing = nullptr;
        *nothing = 1;
        return 0;
    }

    QTemporaryDir folder;
    qputenv("CADCAT_LOG_DIR", folder.path().toLocal8Bit());
    for (int i = 10; i < 35; ++i) {
        QFile old(folder.filePath(QStringLiteral("cadcat-200001%1-000000-1.log").arg(i)));
        check(old.open(QIODevice::WriteOnly), "an old file");
    }
    log_line(QStringLiteral("no log yet"));
    check(log_path().isEmpty(), "nothing before the start");

    log_start(QStringLiteral("1.2"));
    log_line(QStringLiteral("first\nsecond"));
    log_line(QString(2000, QLatin1Char('x')));
    const QString text = read(log_path());
    check(text.contains(QStringLiteral("Modeleta 1.2")), "the first line names the version");
    check(text.contains(QStringLiteral("first | second\n")), "one entry is one line, on disk at once");
    check(!text.contains(QString(800, QLatin1Char('x'))) && text.contains(QStringLiteral(" ...")), "a long line is cut");
    const QStringList kept = QDir(folder.path()).entryList({QStringLiteral("cadcat-*.log")}, QDir::Files, QDir::Name);
    check(kept.size() == 20, "twenty files are kept");
    check(!kept.contains(QStringLiteral("cadcat-20000110-000000-1.log")), "the oldest go");

#ifdef Q_OS_WIN
    QTemporaryDir crashed;
    QProcess child;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("CADCAT_LOG_DIR"), crashed.path());
    environment.remove(QStringLiteral("CADCAT_CRASH_LOG"));
    child.setProcessEnvironment(environment);
    child.start(application.applicationFilePath(), {QStringLiteral("crash")});
    check(child.waitForFinished(120000), "the crashing program ends");
    const QStringList left = QDir(crashed.path()).entryList({QStringLiteral("cadcat-*.log")}, QDir::Files);
    const QString stack = left.size() == 1 ? read(crashed.filePath(left.first())) : QString();
    check(stack.contains(QStringLiteral("before the crash")), "the lines before the crash are there");
    check(stack.contains(QStringLiteral("CRASH, code c0000005")), "the crash is named");
    check(stack.contains(QStringLiteral("NgLogTests.cpp")), "the stack names the source line");
#endif

    std::printf(failures == 0 ? "log ok\n" : "%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
