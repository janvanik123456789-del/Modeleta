// SPDX-License-Identifier: MIT
// Check Geometry: what is wrong with the bodies of the part (the kernel's check_geometry), listed in a panel on the right; a
// line clicked lights the place in the view. It only reads: nothing in the design changes.

#include "NgShell.hpp"

#include "NgDocument.hpp"
#include "NgTreeOverlay.hpp"
#include "NgViewer.hpp"

#include <QApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace cadcat {

namespace {

// What a finding is called in the list; `value` is its measure (mm) where it has one.
QString finding_text(const QJsonObject &finding) {
    const QString kind = finding.value(QStringLiteral("kind")).toString();
    const QString value = QLocale().toString(finding.value(QStringLiteral("value")).toDouble(), 'g', 4);
    const auto say = [](const char *text) { return QCoreApplication::translate("cadcat", text); };
    if (kind == QLatin1String("opening")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Open edge, length %1 mm")).arg(value);
    }
    if (kind == QLatin1String("gap")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Gap %1 mm")).arg(QLocale().toString(finding.value(QStringLiteral("largest")).toDouble(), 'g', 4));
    }
    if (kind == QLatin1String("small_edge") || kind == QLatin1String("collapsed_edge")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Tiny edge %1 mm")).arg(value);
    }
    if (kind == QLatin1String("small_face") || kind == QLatin1String("collapsed_face")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Narrow face %1 mm")).arg(value);
    }
    if (kind == QLatin1String("self_intersecting_face")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "A face crosses itself"));
    }
    if (kind == QLatin1String("intersecting_faces")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Faces cross each other"));
    }
    if (kind == QLatin1String("orientation")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "A face is turned the wrong way"));
    }
    if (kind == QLatin1String("inside_out")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "The solid is inside out"));
    }
    if (kind == QLatin1String("non_manifold_edge") || kind == QLatin1String("non_manifold_vertex")) {
        return say(QT_TRANSLATE_NOOP("cadcat", "Faces meet where a solid cannot"));
    }
    return say(QT_TRANSLATE_NOOP("cadcat", "Invalid geometry (%1)")).arg(finding.value(QStringLiteral("detail")).toString());
}

} // namespace

void NgShell::check_dialog(Doc &doc_ref) {
    Doc *doc = &doc_ref;
    NgViewer *viewer = doc->viewer;

    auto *dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("check_panel"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("cadcat", "Check Geometry"));
    dialog->setMinimumWidth(260);
    auto *layout = new QVBoxLayout(dialog);
    auto *list = new QListWidget(dialog);
    list->setObjectName(QStringLiteral("check_list"));
    list->setMinimumHeight(180);
    layout->addWidget(list, 1);
    auto *form = new QFormLayout;
    auto *gap = new QDoubleSpinBox(dialog);
    gap->setRange(0.0, 100.0);
    gap->setDecimals(3);
    gap->setValue(1.0);
    gap->setSuffix(QStringLiteral(" mm"));
    gap->setKeyboardTracking(false);
    form->addRow(QCoreApplication::translate("cadcat", "Look for gaps up to:"), gap);
    layout->addLayout(form);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    auto *again = new QPushButton(QCoreApplication::translate("cadcat", "Check Again"), dialog);
    auto *close = new QPushButton(QCoreApplication::translate("cadcat", "Close"), dialog);
    close->setObjectName(QStringLiteral("form_ok"));
    again->setAutoDefault(false);
    buttons->addStretch();
    buttons->addWidget(again);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    const auto rows = std::make_shared<QList<QJsonObject>>();   // beside the list: what a line lights
    const auto run = [this, doc, list, gap, status, rows] {
        if (std::find(docs_.begin(), docs_.end(), doc) == docs_.end()) {
            return;
        }
        list->clear();
        rows->clear();
        const auto add = [list, rows](const QString &text, const QJsonObject &what, bool heading) {
            auto *item = new QListWidgetItem(heading ? text : QStringLiteral("    ") + text, list);
            if (heading) {
                QFont font = item->font();
                font.setBold(true);
                item->setFont(font);
            }
            rows->append(what);
        };
        QApplication::setOverrideCursor(Qt::WaitCursor);
        try {
            const auto query = [doc](const QJsonObject &what) {
                return QJsonDocument::fromJson(QByteArray::fromStdString(doc->document->query(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString())));
            };
            QJsonArray bodies;
            for (const QJsonValue &row : query({{QStringLiteral("query"), QStringLiteral("bodies")}}).array()) {
                const QString kind = row.toObject().value(QStringLiteral("kind")).toString();
                if ((kind == QLatin1String("solid") || kind == QLatin1String("sheet")) && row.toObject().value(QStringLiteral("visible")).toBool(true)) {
                    bodies.append(row.toObject().value(QStringLiteral("uid")));
                }
            }
            if (bodies.isEmpty()) {
                status->setText(QCoreApplication::translate("cadcat", "The part has no body or surface to check"));
            } else {
                const QJsonObject answer = query({{QStringLiteral("query"), QStringLiteral("check_geometry")}, {QStringLiteral("bodies"), bodies},
                                                  {QStringLiteral("gap"), gap->value()}})
                                               .object();
                const QJsonArray findings = answer.value(QStringLiteral("findings")).toArray();
                int surfaces = 0;
                for (const QJsonValue &value : answer.value(QStringLiteral("bodies")).toArray()) {
                    const QJsonObject body = value.toObject();
                    const QString uid = body.value(QStringLiteral("body")).toString();
                    const bool solid = body.value(QStringLiteral("kind")).toString() == QLatin1String("solid");
                    surfaces += solid ? 0 : 1;
                    QList<QJsonObject> mine;
                    for (const QJsonValue &finding : findings) {
                        if (finding.toObject().value(QStringLiteral("body")).toString() == uid) {
                            mine.append(finding.toObject());
                        }
                    }
                    const QString kind = solid ? QCoreApplication::translate("cadcat", "solid")
                                               : QCoreApplication::translate("cadcat", "surface, not a solid");
                    const QString verdict = mine.isEmpty() ? QCoreApplication::translate("cadcat", "no faults")
                                                           : QCoreApplication::translate("cadcat", "faults: %1").arg(mine.size());
                    add(QStringLiteral("%1 (%2): %3").arg(body.value(QStringLiteral("name")).toString(), kind, verdict),
                        {{QStringLiteral("body"), uid}}, true);
                    for (const QJsonObject &finding : std::as_const(mine)) {
                        add(finding_text(finding), finding, false);
                    }
                }
                status->setText(findings.isEmpty() && surfaces == 0 ? QCoreApplication::translate("cadcat", "No faults found")
                                                                    : QCoreApplication::translate("cadcat", "Click a line to see the place"));
            }
        } catch (const KernelError &error) {
            status->setText(QString::fromStdString(error.what()));
        }
        QApplication::restoreOverrideCursor();
    };
    connect(list, &QListWidget::currentRowChanged, dialog, [viewer, rows](int row) {
        if (row < 0 || row >= rows->size()) {
            return;
        }
        const QJsonObject what = rows->at(row);
        if (!what.contains(QStringLiteral("kind"))) {
            viewer->set_held(QJsonObject{{QStringLiteral("body"), what.value(QStringLiteral("body"))}});
            return;
        }
        viewer->hold_finding(what);
    });
    connect(gap, &QDoubleSpinBox::valueChanged, dialog, run);
    connect(again, &QPushButton::clicked, dialog, run);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(dialog, &QDialog::finished, this, [this, doc, viewer] {
        if (std::find(docs_.begin(), docs_.end(), doc) != docs_.end()) {
            viewer->drop_picks();
        }
    });
    run();
    dock_form(dialog);
    hint_->setText(QCoreApplication::translate("cadcat", "Check Geometry: click a line of the list"));
}

} // namespace cadcat
