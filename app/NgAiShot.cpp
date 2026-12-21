// SPDX-License-Identifier: MIT
//
// Development aid: shows Options > AI on its own, finds the local models, tests the first one and writes a picture of the page.
// Nothing is saved.   cadcat-ai-shot <file.png>

#include "NgAiPanel.hpp"

#include <QApplication>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QTranslator>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QStringList arguments = QApplication::arguments();
    if (arguments.size() < 3) {
        return 2;
    }
    QTranslator czech;
    if (czech.load(arguments.at(2))) {
        QApplication::installTranslator(&czech);
    }
    cadcat::NgAiPanel panel;
    panel.resize(640, 640);
    panel.show();
    QObject::connect(&panel, &cadcat::NgAiPanel::finished, &app, [&] {
        QTimer::singleShot(300, &app, [&] {
            panel.grab().save(arguments.at(1));
            app.quit();
        });
    });
    for (QPushButton *button : panel.findChildren<QPushButton *>()) {
        if (button->text() == QCoreApplication::translate("cadcat", "Find automatically")) {
            QTimer::singleShot(200, button, [button] { button->click(); });
        }
    }
    QTimer::singleShot(5000, &panel, [&] { panel.run_test(); });
    QTimer::singleShot(120000, &app, [&] { app.exit(3); });
    return app.exec();
}
