// SPDX-License-Identifier: MIT
//
// modeleta-ui.exe: Modeleta's new GUI (docs/PROHLIZEC.md), built step by step beside the inherited one.
//   modeleta-ui [file]                        opens the file
//   MODELETA_UI_SHOT=picture.png modeleta-ui file
//                                             opens the file, takes a picture of the window and ends (for checks)
//   MODELETA_UI_SETTINGS_SHOT=picture.png modeleta-ui
//                                             a picture of the Settings window

#include "MainWindow.hpp"
#include "NgLog.hpp"
#include "SettingsDialog.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QTranslator>

// Qt's own Czech file lacks these button texts; ours (ui_cs.ts, context QPlatformTheme) supplies them.
[[maybe_unused]] static const char *const qt_missing[] = {QT_TRANSLATE_NOOP("QPlatformTheme", "Cancel"),
    QT_TRANSLATE_NOOP("QPlatformTheme", "Close"), QT_TRANSLATE_NOOP("QPlatformTheme", "Apply"),
    QT_TRANSLATE_NOOP("QPlatformTheme", "Restore Defaults")};

int main(int argc, char *argv[]) {
    cadcat::log_crashes();
    QApplication application(argc, argv);
    // The same name as the inherited GUI: one set of settings (language, mouse, layouts) for both.
    QApplication::setApplicationName(QStringLiteral("Modeleta"));
    QApplication::setOrganizationName(QStringLiteral("Modeleta"));
    {
        QIcon logo;
        for (const int px : {16, 24, 32, 48, 64, 128, 256}) {
            logo.addFile(QStringLiteral(":/brand/modeleta-%1.png").arg(px), QSize(px, px));
        }
        QApplication::setWindowIcon(logo);
    }
    cadcat::log_start(QStringLiteral("ui, built %1").arg(QFileInfo(QCoreApplication::applicationFilePath()).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
    cadcat::log_watch(application);

    // The language chosen in the settings (shared with the inherited GUI); MODELETA_LANG wins.
    const QString language = qEnvironmentVariableIsSet("MODELETA_LANG") ? qEnvironmentVariable("MODELETA_LANG")
                                                                        : QSettings().value(QStringLiteral("general/language")).toString();
    // Numbers as the language writes them (a decimal comma in Czech).
    QLocale::setDefault(language == QLatin1String("cs") ? QLocale(QLocale::Czech, QLocale::Czechia) : QLocale(QLocale::English, QLocale::UnitedKingdom));
    QTranslator own_texts;
    QTranslator qt_texts;
    if (!language.isEmpty()) {
        if (own_texts.load(QStringLiteral(":/i18n/ui_%1.qm").arg(language))) {
            QApplication::installTranslator(&own_texts);
        }
        if (qt_texts.load(QStringLiteral("qtbase_%1").arg(language), QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
            QApplication::installTranslator(&qt_texts);
        }
    }

    modeleta::MainWindow window;
    if (qEnvironmentVariableIsSet("MODELETA_UI_SHOT")) {
        // The picture is taken off the screen: the window stays on top of the others until then.
        window.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    window.show();
    const QStringList arguments = QApplication::arguments();
    if (arguments.size() > 1) {
        window.open_path(arguments.at(1));
    }
    // MODELETA_UI_SETTINGS_SHOT=picture.png: the Settings window's picture, for checks.
    const QString settings_shot = qEnvironmentVariable("MODELETA_UI_SETTINGS_SHOT");
    if (!settings_shot.isEmpty()) {
        auto *dialog = new modeleta::SettingsDialog(&window);
        dialog->show();
        QTimer::singleShot(1500, dialog, [dialog, settings_shot] {
            dialog->grab().save(settings_shot);
            QApplication::quit();
        });
    }
    // MODELETA_UI_MEASURE_PROBE=b1,b2: measuring on, then a real left click on the middle of body b1 and of body b2
    // (indices into the bodies shown), before MODELETA_UI_SHOT takes its picture.
    const QString probe = qEnvironmentVariable("MODELETA_UI_MEASURE_PROBE");
    if (!probe.isEmpty()) {
        QTimer::singleShot(1500, &window, [&window, probe] { window.probe_measure(probe); });
    }
    // MODELETA_UI_TREE_PROBE=pick,hide: a click on body `pick`, Hide/Show on body `hide` (-1: none), for a picture.
    const QString tree_probe = qEnvironmentVariable("MODELETA_UI_TREE_PROBE");
    if (!tree_probe.isEmpty()) {
        QTimer::singleShot(1500, &window, [&window, tree_probe] {
            const QStringList two = tree_probe.split(QLatin1Char(','));
            window.probe_tree(two.value(0, QStringLiteral("-1")).toInt(), two.value(1, QStringLiteral("-1")).toInt());
        });
    }
    // MODELETA_UI_SECTION_PROBE=YZ (or XY, ZX; "+t" adds the whole model see-through): the section on, for a picture.
    const QString section_probe = qEnvironmentVariable("MODELETA_UI_SECTION_PROBE");
    if (!section_probe.isEmpty()) {
        QTimer::singleShot(1500, &window, [&window, section_probe] {
            window.probe_section(section_probe.section(QLatin1Char('+'), 0, 0), section_probe.contains(QLatin1String("+t")));
        });
    }
    const QString shot = qEnvironmentVariable("MODELETA_UI_SHOT");
    if (!shot.isEmpty()) {
        QTimer::singleShot(3000, &window, [&window, shot] {
            // The screen's picture of the window: OpenGL and the tree's own window show as they are seen.
            const QRect frame = window.frameGeometry();
            window.screen()->grabWindow(0, frame.x(), frame.y(), frame.width(), frame.height()).save(shot);
            QApplication::quit();
        });
    }
    return QApplication::exec();
}
