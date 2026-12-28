// SPDX-License-Identifier: MIT
#include "NgViewSketch.hpp"

#include "NgDocument.hpp"
#include "NgDrawingStage.hpp"
#include "NgSheetSurface.hpp"
#include "NgSketcher.hpp"
#include "mitcad/drawings/DrawingSheetView.hpp"
#include "mitcad/drawings/DrawingWorkspace.hpp"

#include <QEvent>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace cadcat {

namespace {

// The name of the layer that stands for the sheet itself.
const char *const kSheetLayer = "sheet-drawing";

// The name the sketcher gives its sketch while the kernel works on a view's layer: no feature has this number.
const char *const kLayerSketch = "F999999";

QString words(const char *text) {
    return QCoreApplication::translate("cadcat", text);
}

}   // namespace

NgViewSketch *NgViewSketch::attach(NgDrawingStage &stage, NgDocument &document) {
    return new NgViewSketch(stage, document);
}

NgViewSketch::NgViewSketch(NgDrawingStage &stage, NgDocument &document) : QObject(&stage), stage_(stage), document_(document) {
    stage.installEventFilter(this);   // the window closing puts the sketcher away
}

bool NgViewSketch::eventFilter(QObject *watched, QEvent *event) {
    if (watched == &stage_ && event->type() == QEvent::Close) {
        close();
    }
    return QObject::eventFilter(watched, event);
}

bool NgViewSketch::point_kernel(bool on, double *x, double *y, double *scale) {
    QJsonObject command{{"cmd", "edit_view_sketch"}, {"drawing", stage_.drawing()}, {"view", view_}, {"sketcher", on}};
    if (on) {   // what is drawn takes the pen of the graphic bar
        command.insert(QStringLiteral("pen_width"), stage_.pen_width());
        command.insert(QStringLiteral("pen_pattern"), stage_.pen_pattern());
        if (stage_.pen_color().isValid()) {
            command.insert(QStringLiteral("pen_color"), stage_.pen_color().name());
        }
    }
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
            document_.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
        const QString failure = answer.value(QStringLiteral("error")).toString();
        if (!failure.isEmpty()) {
            say(failure);
            return false;
        }
        if (x != nullptr) {
            const QJsonArray origin = answer.value(QStringLiteral("origin")).toArray();
            *x = origin.at(0).toDouble();
            *y = origin.at(1).toDouble();
            *scale = answer.value(QStringLiteral("scale")).toDouble(1.0);
        }
        return true;
    } catch (const std::exception &e) {
        say(QString::fromUtf8(e.what()));
        return false;
    }
}

int NgViewSketch::sheet_view(bool make) {
    auto *sheet = qobject_cast<mitcad::drawings::DrawingSheetView *>(stage_.workspace().sheetView());
    if (sheet == nullptr) {
        return 0;
    }
    for (const mitcad::drawings::SheetView &view : sheet->views()) {
        for (const QJsonValue &layer : view.json.value(QStringLiteral("sketches")).toArray()) {
            if (layer.toObject().value(QStringLiteral("name")).toString() == QLatin1String(kSheetLayer)) {
                return view.id;
            }
        }
    }
    if (!make) {
        return 0;
    }
    const auto run = [this](const QJsonObject &command) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(
            document_.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString()))).object();
    };
    try {
        const QJsonObject made = run({{"cmd", "add_drawing_view"}, {"drawing", stage_.drawing()}, {"sheet", stage_.workspace().sheet()},
                                      {"type", "base"}, {"subject", QJsonObject{{"type", "empty"}}}, {"scale", "1:1"}, {"at", QJsonArray{0, 0}}});
        const int id = made.value(QStringLiteral("view")).toInt();
        if (id == 0) {
            say(made.value(QStringLiteral("error")).toString());
            return 0;
        }
        run({{"cmd", "edit_view_sketch"}, {"drawing", stage_.drawing()}, {"view", id}, {"new_layer", kSheetLayer}});
        made_view_ = id;
        return id;
    } catch (const std::exception &e) {
        say(QString::fromUtf8(e.what()));
        return 0;
    }
}

bool NgViewSketch::open(int view) {
    auto *sheet = qobject_cast<mitcad::drawings::DrawingSheetView *>(stage_.workspace().sheetView());
    if (sheet == nullptr) {
        return false;
    }
    int target = view != 0 ? view : sheet->activeView();
    if (sketcher_ && (target == view_ || (target == 0 && view_ == sheet_view(false)))) {
        return true;
    }
    close();
    stage_.begin_tool(NgDrawingStage::Tool::None);
    if (target == 0) {
        target = sheet_view(true);
    }
    if (target == 0) {
        return false;
    }
    view_ = target;
    double x = 0, y = 0, scale = 1;
    if (!point_kernel(true, &x, &y, &scale)) {
        return false;
    }
    stage_.set_marks_hidden(true);
    surface_ = new NgSheetSurface(*sheet, QPointF(x, y), scale, this);
    surface_->pick = [this](const QPointF &at, const char *want, double reach) {
        auto *over = qobject_cast<mitcad::drawings::DrawingSheetView *>(stage_.workspace().sheetView());
        const int under = over != nullptr ? over->viewAt(at) : 0;
        const QJsonObject query{{"query", "drawing_pick"}, {"drawing", stage_.drawing()}, {"sheet", stage_.workspace().sheet()},
                                {"view", under != 0 ? under : view_}, {"at", QJsonArray{at.x(), at.y()}}, {"want", want}, {"reach", reach}};
        try {
            return QJsonDocument::fromJson(QByteArray::fromStdString(
                document_.query(QJsonDocument(query).toJson(QJsonDocument::Compact).toStdString()))).object();
        } catch (const std::exception &) {   // (a view that cannot be asked gives nothing)
            return QJsonObject();
        }
    };
    sketcher_ = new NgSketcher(document_, *surface_, this);
    surface_->delete_key = [this] {
        if (sketcher_) {
            sketcher_->delete_selection();
        }
    };
    sketcher_->set_prompt([this](const QString &title, double &value, bool allow_negative) {
        bool ok = false;
        const double given = QInputDialog::getDouble(&stage_, title, title, value, allow_negative ? -1e9 : 0.0, 1e9, 3, &ok);
        if (ok) {
            value = given;
        }
        return ok;
    });
    connect(sketcher_, &NgSketcher::status, this, [this](const QString &text) { say(text); });
    connect(sketcher_, &NgSketcher::error, this, [this](const QString &text) { say(text); });
    connect(sketcher_, &NgSketcher::changed, this, [this] { redraw_sheet(); });
    connect(sketcher_, &NgSketcher::left, this, [this] { close(); });   // Esc with nothing in hand
    if (!sketcher_->resume(QString::fromLatin1(kLayerSketch))) {
        close();
        return false;
    }
    redraw_sheet();
    emit opened();
    return true;
}

void NgViewSketch::close() {
    if (closing_ || !sketcher_) {
        return;
    }
    closing_ = true;
    stage_.set_marks_hidden(false);
    sketcher_->end();
    sketcher_->disconnect(this);
    sketcher_->deleteLater();   // (it may be the one calling)
    sketcher_ = nullptr;
    surface_->end_sketch();
    surface_->deleteLater();
    surface_ = nullptr;
    point_kernel(false, nullptr, nullptr, nullptr);
    redraw_sheet();
    // The sheet's view made for this run and left empty goes again.
    if (made_view_ != 0) {
        auto *sheet = qobject_cast<mitcad::drawings::DrawingSheetView *>(stage_.workspace().sheetView());
        for (const mitcad::drawings::SheetView &view : sheet != nullptr ? sheet->views() : QVector<mitcad::drawings::SheetView>()) {
            if (view.id != made_view_) {
                continue;
            }
            bool drawn = false;
            for (const QJsonValue &layer : view.json.value(QStringLiteral("sketches")).toArray()) {
                drawn = drawn || !layer.toObject().value(QStringLiteral("curves")).toArray().isEmpty();
            }
            if (!drawn) {
                const QJsonObject command{{"cmd", "delete_drawing_view"}, {"drawing", stage_.drawing()}, {"view", made_view_}};
                try {
                    document_.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
                } catch (const std::exception &) {
                }
                redraw_sheet();
            }
            break;
        }
        made_view_ = 0;
    }
    closing_ = false;
    emit closed();
}

void NgViewSketch::pen_changed() {
    if (sketcher_) {
        point_kernel(true, nullptr, nullptr, nullptr);
    }
}

void NgViewSketch::pen_to_selection(Pen what) {
    const QStringList curves = sketcher_ ? sketcher_->selected_curves() : QStringList();
    if (curves.isEmpty()) {
        return;
    }
    QJsonObject command{{"cmd", "edit_view_sketch"}, {"drawing", stage_.drawing()}, {"view", view_},
                        {"set_pen", QJsonArray::fromStringList(curves)}};
    if (what == Pen::Color) {
        command.insert(QStringLiteral("pen_color"), stage_.pen_color().isValid() ? stage_.pen_color().name() : QString());
    } else if (what == Pen::Width) {
        command.insert(QStringLiteral("pen_width"), stage_.pen_width());
    } else {
        command.insert(QStringLiteral("pen_pattern"), stage_.pen_pattern());
    }
    try {
        document_.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
    } catch (const std::exception &e) {
        say(QString::fromUtf8(e.what()));
        return;
    }
    reload();
}

void NgViewSketch::reload() {
    if (sketcher_) {
        redraw_sheet();
        sketcher_->refresh();
    }
}

void NgViewSketch::redraw_sheet() {
    stage_.refresh();
}

void NgViewSketch::say(const QString &text) {
    if (stage_.status) {
        stage_.status(text);
    }
}

}   // namespace cadcat
