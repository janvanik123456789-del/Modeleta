// SPDX-License-Identifier: MIT
//
// CADCAT's entry point. The GUI is the shell window; `cadcat --smoke
// <file.mitpart>` runs a kernel round trip without a window (new part,
// save, open, save) and prints its report - the P0 proof that the GUI,
// the bridge and the kernel work together. `cadcat --feature-smoke`
// adds the P1 round trip: a box into a new part, renamed, read back
// from the timeline and the bodies, saved and opened again. `cadcat
// --demo` opens the shell over a new part with a box the kernel's own
// command made: a quick look at the 3D view with geometry in it. `--demo-product`
// opens the shell over a product with two components and a box in each,
// the ground the Product tree of P3 stands on.

#include "NgDocument.hpp"
#include "NgLog.hpp"
#include "NgWindowTests.hpp"
#include "NgCommands.hpp"
#include "NgShell.hpp"

#include "NgGeneralSettings.hpp"

#include <QLibraryInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTranslator>
#include <QApplication>
#include <QIcon>
#include <QStandardPaths>
#include <QSettings>
#include <QTemporaryDir>
#include <QDateTime>
#include <QEvent>
#include <QMetaObject>
#include <QObject>
#include <Standard_Failure.hxx>
#include <exception>
#include <typeinfo>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbghelp.h>
#endif

namespace cadcat {
namespace {

// The smoke test's output line, visible in the console that started the
// windowed program (the Windows GUI subsystem owns no console of its own).
void report(const QString &line) {
#ifdef Q_OS_WIN
    static const bool attached = AttachConsole(ATTACH_PARENT_PROCESS) != 0;
    static FILE *out = [] -> FILE * {
        if (!attached) {
            return nullptr;
        }
        if (freopen("CONOUT$", "w", stdout) == nullptr) {
            return nullptr;
        }
        return stdout;
    }();
    if (out != nullptr) {
        const std::string text = line.toStdString() + "\n";
        fwrite(text.data(), 1, text.size(), out);
        fflush(out);
    } else {
        // Started without a console of our own: the caller may have
        // redirected our stderr - answer there instead of losing the line.
        const std::string text = line.toStdString() + "\n";
        fwrite(text.data(), 1, text.size(), stderr);
        fflush(stderr);
    }
#else
    qInfo().noquote() << line;
#endif
}

int smoke(const QString &file) {
    const std::string path = file.toStdString();
    try {
        auto document = NgDocument::new_part();
        document->save_as(path);
        const qint64 size = QFileInfo(file).size();
        if (size <= 0) {
            report(QStringLiteral("smoke FAIL: %1 was not written").arg(file));
            return 1;
        }
        const auto reopened = NgDocument::open(path);
        document->save_as(path);
        report(QStringLiteral("smoke ok: %1 written (%2 bytes), reopened, re-saved")
                   .arg(file)
                   .arg(size));
        return 0;
    } catch (const KernelError &error) {
        report(QStringLiteral("smoke FAIL: %1").arg(QString::fromStdString(error.what())));
        return 1;
    }
}

// The P1 round trip the shell's Part Design menu runs: a box feature,
// a rename, the timeline and the bodies as the tree reads them, save,
// open. The console proof of the commands behind the dialog.
int feature_smoke() {
    const QString file =
        QDir::temp().filePath(QStringLiteral("cadcat_feature_smoke.mitpart"));
    try {
        auto document = NgDocument::new_part();
        const QJsonObject added = QJsonDocument::fromJson(QByteArray::fromStdString(
            document->command(R"({"cmd":"add_feature","def":{"type":"box","plane":"xy","corner":[0,0],"length":30,"width":20,"height":10,"operation":"new_body","participants":[]}})")))
                                    .object();
        const QString uid = added.value(QStringLiteral("uid")).toString();
        if (uid.isEmpty()) {
            report(QStringLiteral("feature-smoke FAIL: add_feature said %1")
                       .arg(QJsonDocument(added).toJson(QJsonDocument::Compact)));
            return 1;
        }
        document->command((QStringLiteral(R"({"cmd":"rename_feature","uid":")") + uid +
                           QStringLiteral(R"(","name":"Kostka"})"))
                              .toStdString());

        const QJsonObject timeline = QJsonDocument::fromJson(QByteArray::fromStdString(
            document->query(R"({"query":"timeline"})"))).object();
        const QJsonArray features = timeline.value(QStringLiteral("features")).toArray();
        if (features.size() != 1 ||
            features.at(0).toObject().value(QStringLiteral("name")).toString() !=
                QStringLiteral("Kostka")) {
            report(QStringLiteral("feature-smoke FAIL: timeline is %1")
                       .arg(QString::fromUtf8(QJsonDocument(timeline).toJson(QJsonDocument::Compact))));
            return 1;
        }
        const QJsonDocument bodies = QJsonDocument::fromJson(QByteArray::fromStdString(
            document->query(R"({"query":"bodies"})")));
        const QJsonArray shown = bodies.isArray()
                                     ? bodies.array()
                                     : bodies.object().value(QStringLiteral("bodies")).toArray();
        if (shown.size() != 1) {
            report(QStringLiteral("feature-smoke FAIL: %1 bodies").arg(shown.size()));
            return 1;
        }

        document->save_as(file.toStdString());
        const auto reopened = NgDocument::open(file.toStdString());
        const QJsonObject again = QJsonDocument::fromJson(QByteArray::fromStdString(
            reopened->query(R"({"query":"timeline"})"))).object();
        if (again.value(QStringLiteral("features")).toArray().size() != 1) {
            report(QStringLiteral("feature-smoke FAIL: the reopened file has another timeline"));
            return 1;
        }
        QFile::remove(file);
        report(QStringLiteral("feature-smoke ok: box added, renamed, saved, reopened"));
        return 0;
    } catch (const KernelError &error) {
        report(QStringLiteral("feature-smoke FAIL: %1")
                   .arg(QString::fromStdString(error.what())));
        return 1;
    }
}

// A new part carrying one box the kernel's own `box` command made (the
// command's parameters are its 60 x 40 x 25 mm). Null with the failure
// reported when the kernel refuses it.
std::unique_ptr<NgDocument> demo_part() {
    try {
        auto document = NgDocument::new_part();
        const std::string answer = document->command(
            R"({"cmd":"add_feature","def":{"type":"box","plane":"xy","corner":[0,0],"length":60,"width":40,"height":25,"operation":"new_body","participants":[]}})");
        const QJsonObject report_of_box = QJsonDocument::fromJson(
            QByteArray::fromStdString(answer)).object();
        const QString error = report_of_box.value(QStringLiteral("error")).toString();
        if (!error.isEmpty()) {
            report(QStringLiteral("demo FAIL: %1").arg(error));
            return nullptr;
        }
        return document;
    } catch (const KernelError &error) {
        report(QStringLiteral("demo FAIL: %1").arg(QString::fromStdString(error.what())));
        return nullptr;
    }
}

// A new product carrying two components with a box in each (the P3
// demo): create_component and add_feature of the kernel's own commands
// give the Product tree and the placed view real structure to show.
std::unique_ptr<NgDocument> demo_product() {
    try {
        auto document = NgDocument::new_product();
        // The steps of the assembly in order: a component made, a box
        // built in it (the new component is the active one, so the
        // feature lands in it), the second component placed above and
        // its box too.
        const char *steps[] = {
            R"({"cmd":"create_component","name":"Base"})",
            R"({"cmd":"add_feature","def":{"type":"box","plane":"xy","corner":[0,0],"length":60,"width":40,"height":10,"operation":"new_body","participants":[]}})",
            R"({"cmd":"create_component","name":"Cover","transform":{"translation":[0,0,10]}})",
            R"({"cmd":"add_feature","def":{"type":"box","plane":"xy","corner":[-20,-15],"length":40,"width":30,"height":8,"operation":"new_body","participants":[]}})",
        };
        for (const char *step : steps) {
            const QJsonObject answer = QJsonDocument::fromJson(
                QByteArray::fromStdString(document->command(step))).object();
            const QString error = answer.value(QStringLiteral("error")).toString();
            if (!error.isEmpty()) {
                report(QStringLiteral("demo-product FAIL: %1").arg(error));
                return nullptr;
            }
        }
        return document;
    } catch (const KernelError &error) {
        report(QStringLiteral("demo-product FAIL: %1")
                   .arg(QString::fromStdString(error.what())));
        return nullptr;
    }
}

} // namespace
} // namespace cadcat

namespace {

// An exception that escapes a handler (an OCCT failure on a degenerate shape, a std::exception) would end the program
// and take the person's work with it. It is written down (where and what) and the event is dropped instead.
class GuardedApplication : public QApplication {
public:
    using QApplication::QApplication;

    bool notify(QObject *receiver, QEvent *event) override {
        QString what;
        try {
            return QApplication::notify(receiver, event);
        } catch (const Standard_Failure &failure) {
            what = QStringLiteral("OCCT: %1: %2").arg(QString::fromLatin1(typeid(failure).name()),
                                                      QString::fromLatin1(failure.GetMessageString() ? failure.GetMessageString() : ""));
        } catch (const std::exception &error) {
            what = QStringLiteral("std: %1").arg(QString::fromLocal8Bit(error.what()));
        } catch (...) {
            what = QStringLiteral("an unknown exception");
        }
        cadcat::log_line(QStringLiteral("CAUGHT event %1 for %2: %3")
                             .arg(event != nullptr ? static_cast<int>(event->type()) : -1)
                             .arg(receiver != nullptr ? QString::fromLatin1(receiver->metaObject()->className()) : QStringLiteral("-"), what));
        QFile log(QDir::temp().filePath(QStringLiteral("cadcat-errors.log")));
        if (log.open(QIODevice::Append | QIODevice::Text)) {
            log.write((QStringLiteral("event %1 for %2: %3\n")
                           .arg(event != nullptr ? static_cast<int>(event->type()) : -1)
                           .arg(receiver != nullptr ? QString::fromLatin1(receiver->metaObject()->className()) : QStringLiteral("-"), what))
                          .toUtf8());
        }
        return false;
    }
};

} // namespace

// Qt's own Czech file lacks these button texts; ours (loaded first, asked last) supplies it.
[[maybe_unused]] static const char *const qt_missing[] = {QT_TRANSLATE_NOOP("QPlatformTheme", "Cancel"),
    QT_TRANSLATE_NOOP("QPlatformTheme", "Close"), QT_TRANSLATE_NOOP("QPlatformTheme", "Apply")};

// Modeleta was CADCAT: its first start takes over CADCAT's settings and thread tables, so nothing set there is lost.
static void copy_folder(const QString &from, const QString &to) {
    QDir source(from);
    QDir().mkpath(to);
    for (const QFileInfo &entry : source.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const QString target = QDir(to).filePath(entry.fileName());
        if (entry.isDir()) {
            copy_folder(entry.absoluteFilePath(), target);
        } else if (!QFileInfo::exists(target)) {
            QFile::copy(entry.absoluteFilePath(), target);
        }
    }
}

static void take_over_cadcat() {
    QSettings now;
    if (now.allKeys().isEmpty()) {
        QSettings old(QStringLiteral("CADCAT"), QStringLiteral("CADCAT"));
        const QStringList keys = old.allKeys();
        for (const QString &key : keys) {
            now.setValue(key, old.value(key));
        }
        if (!keys.isEmpty()) {
            cadcat::log_line(QStringLiteral("settings taken over from CADCAT: %1 values").arg(keys.size()));
        }
    }
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString old_threads = data + QStringLiteral("/CADCAT/threads"), threads = data + QStringLiteral("/Modeleta/threads");
    if (QFileInfo(old_threads).isDir() && !QFileInfo::exists(threads)) {
        copy_folder(old_threads, threads);
        cadcat::log_line(QStringLiteral("thread tables taken over from CADCAT"));
    }
}

int main(int argc, char *argv[]) {
    cadcat::log_crashes();
    GuardedApplication application(argc, argv);
    // The window tests keep a settings store of their own, in a folder made for the run: what the person chose stays untouched.
    const bool window_tests = QApplication::arguments().contains(QStringLiteral("--window-tests"));
    static QTemporaryDir test_settings;
    if (window_tests) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, test_settings.path());
    }
    QApplication::setApplicationName(window_tests ? QStringLiteral("ModeletaTest") : QStringLiteral("Modeleta"));
    QApplication::setOrganizationName(window_tests ? QStringLiteral("ModeletaTest") : QStringLiteral("Modeleta"));
    QApplication::setApplicationVersion(QStringLiteral("0.5.0"));   // the program's version, shown in its titles
    // Modeleta (2026-12-13): no icons in the menus either - the classic-pattern icons go; Modeleta's own come back one by one.
    QApplication::setAttribute(Qt::AA_DontShowIconsInMenus, true);
    {
        QIcon logo;   // the Modeleta logo on every window (resources/brand)
        for (const int px : {16, 24, 32, 48, 64, 128, 256}) {
            logo.addFile(QStringLiteral(":/brand/modeleta-%1.png").arg(px), QSize(px, px));
        }
        QApplication::setWindowIcon(logo);
    }
    // (the program file's time: __DATE__ would stay as old as this one source)
    cadcat::log_start(QStringLiteral("built %1").arg(QFileInfo(QCoreApplication::applicationFilePath()).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
    cadcat::log_line(QStringLiteral("arguments: %1").arg(QApplication::arguments().mid(1).join(QLatin1Char(' '))));
    cadcat::log_watch(application);
    if (!window_tests) {
        take_over_cadcat();
    }
    cadcat::NgDocument::trace = [](const QString &line) { cadcat::log_line(line); };

    const QStringList arguments = QApplication::arguments();
    const int smoke_at = arguments.indexOf(QStringLiteral("--smoke"));
    if (smoke_at >= 0) {
        if (smoke_at + 1 >= arguments.size()) {
            cadcat::report(QStringLiteral("usage: cadcat --smoke <file.mitpart>"));
            return 2;
        }
        return cadcat::smoke(arguments.at(smoke_at + 1));
    }
    if (arguments.contains(QStringLiteral("--feature-smoke"))) {
        return cadcat::feature_smoke();
    }

    // The language chosen in Options > General (CADCAT_LANG wins). The automated runs keep the source texts:
    // their scripts and pictures are named after them
    // (CADCAT_LANG set on purpose gives translated dialog pictures).
    QTranslator own_texts;
    QTranslator qt_texts;
    const QString language = qEnvironmentVariableIsSet("CADCAT_LANG") ? qEnvironmentVariable("CADCAT_LANG")
                                                                      : cadcat::NgGeneralSettings::load().language;
    // (the CADCAT_DEBUG_* scripts find windows and buttons through shown_as, in any language; they run in the source texts
    // unless CADCAT_LANG asks for a language, which tries the hooks in that language)
    const bool debug_run = !QProcessEnvironment::systemEnvironment().keys().filter(QRegularExpression(QStringLiteral("^CADCAT_DEBUG_"))).isEmpty();
    if ((!arguments.contains(QStringLiteral("--dialog-shots")) && !debug_run) || qEnvironmentVariableIsSet("CADCAT_LANG")) {
        if (own_texts.load(QStringLiteral(":/i18n/cadcat_%1.qm").arg(language.isEmpty() ? QStringLiteral("en") : language))) {   // "en": the program's own command names
            QApplication::installTranslator(&own_texts);
        }
        // Modeleta's own windows taken from ui/ (the Measure panel): their texts, context "ui".
        static QTranslator ui_texts;
        if (!language.isEmpty() && ui_texts.load(QStringLiteral(":/i18n/ui_%1.qm").arg(language))) {
            QApplication::installTranslator(&ui_texts);
        }
        if (!language.isEmpty() && qt_texts.load(QStringLiteral("qtbase_%1").arg(language), QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
            QApplication::installTranslator(&qt_texts);
        }
        // The words a drawing writes by itself ("SKRZ", "ŘEZ") follow it: the kernel reads this.
        qputenv("MODELETA_DRAWING_LANG", language.toUtf8());
    }

    cadcat::NgShell shell;
    if (arguments.contains(QStringLiteral("--demo"))) {
        std::unique_ptr<cadcat::NgDocument> document = cadcat::demo_part();
        if (document == nullptr) {
            return 1;
        }
        // The console line the smoke test is for the P0b view: what the
        // kernel's instances give the viewer before the window opens.
        cadcat::report(QStringLiteral("demo: %1 bodies from the kernel")
                           .arg(document->shown_bodies().size()));
        shell.set_document(std::move(document), QStringLiteral("Demo: a kernel box"));
    } else if (arguments.contains(QStringLiteral("--demo-product"))) {
        std::unique_ptr<cadcat::NgDocument> document = cadcat::demo_product();
        if (document == nullptr) {
            return 1;
        }
        cadcat::report(QStringLiteral("demo-product: %1 placed bodies from the kernel")
                           .arg(document->shown_bodies().size()));
        shell.set_document(std::move(document),
                           QStringLiteral("Demo: two boxes in an assembly"));
    }

    // Any other argument is a file to open - one subwindow each, the
    // way the desktop hands files to a multi-window program. The name
    // after --shot belongs to the option, not to this list.
    const int shot_at = arguments.indexOf(QStringLiteral("--shot"));
    const int tree_shot_at = arguments.indexOf(QStringLiteral("--tree-shot"));
    const int drawing_shot_at = arguments.indexOf(QStringLiteral("--drawing-shot"));
    const int dialog_shots_arg = arguments.indexOf(QStringLiteral("--dialog-shots"));
    if (window_tests) {   // the test ui.window
        QCoreApplication::processEvents();
        shell.prepare_command_listing();
        QCoreApplication::processEvents();
        QStringList problems;
        const bool ok = cadcat::ng_window_tests(&shell, &problems);
        cadcat::report(problems.join(QLatin1Char('\n')));
        for (const QString &problem : problems) {
            cadcat::log_line(QStringLiteral("window-tests: ") + problem);
        }
        return ok ? 0 : 1;
    }
    const int check_at = arguments.indexOf(QStringLiteral("--check-commands"));
    if (check_at >= 0 && check_at + 1 < arguments.size()) {   // the test commands.info
        QCoreApplication::processEvents();
        shell.prepare_command_listing();
        QCoreApplication::processEvents();
        QStringList problems;
        const bool ok = cadcat::ng_check_commands(&shell, arguments.at(check_at + 1), &problems);
        cadcat::report(problems.join(QLatin1Char('\n')));
        for (const QString &problem : problems) {   // a test has no console: the running log keeps them
            cadcat::log_line(QStringLiteral("check-commands: ") + problem);
        }
        return ok ? 0 : 1;
    }
    const int doc_at = arguments.indexOf(QStringLiteral("--write-commands-doc"));
    const int doc_check_at = arguments.indexOf(QStringLiteral("--check-commands-doc"));
    if ((doc_at >= 0 && doc_at + 1 < arguments.size()) || (doc_check_at >= 0 && doc_check_at + 1 < arguments.size())) {
        QCoreApplication::processEvents();
        shell.prepare_command_listing();
        QCoreApplication::processEvents();
        if (doc_at >= 0) {
            return cadcat::ng_write_commands_markdown(&shell, arguments.at(doc_at + 1)) ? 0 : 1;
        }
        QString problem;
        const bool same = cadcat::ng_check_commands_markdown(&shell, arguments.at(doc_check_at + 1), &problem);
        if (!same) {
            cadcat::report(problem);
            cadcat::log_line(QStringLiteral("check-commands-doc: ") + problem);
        }
        return same ? 0 : 1;
    }
    const int dump_at = arguments.indexOf(QStringLiteral("--dump-commands"));
    if (dump_at >= 0 && dump_at + 1 < arguments.size()) {
        QCoreApplication::processEvents();   // once every toolbar stands
        shell.prepare_command_listing();
        QCoreApplication::processEvents();
        return cadcat::ng_dump_commands(&shell, arguments.at(dump_at + 1)) ? 0 : 1;
    }
    const QStringList files = arguments.mid(1);
    for (int index = 0; index < files.size(); ++index) {
        const QString &file = files.at(index);
        if (file.startsWith(QLatin1Char('-')) || index == shot_at || index == tree_shot_at || index == drawing_shot_at || index == dialog_shots_arg) {
            continue;   // the file --shot / --tree-shot will write, not one to open
        }
        shell.openPath(file);
    }

    // `--shot <file>`: the focused view's own buffer to an image, then
    // the program ends - the automated look at the 3D view.
    if (shot_at >= 0 && shot_at + 1 < arguments.size()) {
        const QString shot = arguments.at(shot_at + 1);
        bool has_delay = false;   // CADCAT_SHOT_DELAY (ms): time to act on the window first
        const int delay = qEnvironmentVariableIntValue("CADCAT_SHOT_DELAY", &has_delay);
        QTimer::singleShot(has_delay ? delay : 3000, &application, [&shell, shot] {
            cadcat::report(shell.dump_view(shot)
                               ? QStringLiteral("demo shot: %1").arg(shot)
                               : QStringLiteral("demo shot FAILED"));
            QCoreApplication::quit();
        });
    }

    // `--drawing-shot <file>`: a drawing of the file opened is made, three views put on it and its window written to an image.
    if (drawing_shot_at >= 0 && drawing_shot_at + 1 < arguments.size()) {
        const QString shot = arguments.at(drawing_shot_at + 1);
        QTimer::singleShot(4000, &application, [&shell, shot] {
            cadcat::report(shell.dump_drawing(shot) ? QStringLiteral("drawing shot: %1").arg(shot)
                                                    : QStringLiteral("drawing shot FAILED"));
            QCoreApplication::quit();
        });
    }

    // `--tree-shot <file>`: the specification tree, painted by its own widget, to an image,
    // then the program ends - the automated look at the tree, with nothing else on the screen
    // able to get into it.
    if (tree_shot_at >= 0 && tree_shot_at + 1 < arguments.size()) {
        const QString shot = arguments.at(tree_shot_at + 1);
        // A file opens and computes in the background; CADCAT_SHOT_DELAY (ms) waits longer.
        bool has_delay = false;
        const int delay = qEnvironmentVariableIntValue("CADCAT_SHOT_DELAY", &has_delay);
        QTimer::singleShot(has_delay ? delay : 2500, &application, [&shell, shot] {
            cadcat::report(shell.dump_tree(shot) ? QStringLiteral("tree shot: %1").arg(shot)
                                                 : QStringLiteral("tree shot FAILED"));
            QCoreApplication::quit();
        });
    }

    // `--dialog-shots <folder>`: each Insert / Analyze command's dialog to an image (manual pictures), then the program ends.
    const int dialog_shots_at = arguments.indexOf(QStringLiteral("--dialog-shots"));
    if (dialog_shots_at >= 0 && dialog_shots_at + 1 < arguments.size()) {
        const QString folder = arguments.at(dialog_shots_at + 1);
        QTimer::singleShot(4000, &application, [&shell, folder] {
            const int count = shell.dump_dialogs(folder);
            cadcat::report(QStringLiteral("dialog shots: %1 written to %2").arg(count).arg(folder));
            QCoreApplication::quit();
        });
    }

    if (qEnvironmentVariableIsSet("CADCAT_SAVE_INTO")) {
        // Diagnostics: after the load, Save Management saves everything into the named folder.
        QTimer::singleShot(7000, &application, [&shell] { shell.save_into(qEnvironmentVariable("CADCAT_SAVE_INTO")); });
    }

    shell.show();
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_SECTION")) {   // a check of Section Analysis on a part or an assembly
        QTimer::singleShot(2500, &shell, [&shell] { shell.debug_section(qEnvironmentVariable("MODELETA_DEBUG_SECTION")); QCoreApplication::exit(0); });
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_INSERT")) {   // a check of Insert Part
        QTimer::singleShot(2500, &shell, [&shell] { shell.debug_insert(qEnvironmentVariable("MODELETA_DEBUG_INSERT")); QCoreApplication::exit(0); });
    }
    if (qEnvironmentVariableIsSet("MODELETA_CHAT_TRIAL")) {   // a check: a message to the chat, its panel to MODELETA_CHAT_SHOT
        QTimer::singleShot(6000, &shell, [&shell] { shell.chat_trial(qEnvironmentVariable("MODELETA_CHAT_TRIAL"), qEnvironmentVariable("MODELETA_CHAT_SHOT")); });
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_DRAWING_FILE")) {
        QTimer::singleShot(3000, &shell, [&shell] { shell.debug_drawing_file(qEnvironmentVariable("MODELETA_DEBUG_DRAWING_FILE")); QCoreApplication::exit(0); });
    }
    if (qEnvironmentVariableIsSet("MODELETA_DEBUG_OPEN")) {   // a check: a file opened once the window stands, as from the menu
        QTimer::singleShot(3000, &shell, [&shell] { shell.openPath(qEnvironmentVariable("MODELETA_DEBUG_OPEN")); });
    }
    const int result = application.exec();
    cadcat::log_line(QStringLiteral("the program ends"));
    return result;
}

