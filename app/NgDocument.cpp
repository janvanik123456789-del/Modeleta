// SPDX-License-Identifier: MIT

#include "NgDocument.hpp"
#include "NgStepNames.hpp"

#include "mitcad_bridge/lib.h"

#include <mitcad/geometry/shape.hpp>

#include <rust/cxx.h>

#include <cmath>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QDir>
#include <QSaveFile>
#include <functional>
#include <QHash>
#include <QList>
#include <QSet>

#include <set>

namespace cadcat {

struct NgDocument::Impl {
    // Box has no default constructor; give Impl one that leaves the
    // document empty until a factory moves one in.
    Impl() : document(rust::Box<mitcad::Document>::from_raw(nullptr)) {}

    rust::Box<mitcad::Document> document;
};

NgDocument::NgDocument(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

NgDocument::~NgDocument() = default;

namespace {

// The bridge reports kernel errors as Rust errors; hand the shell plain
// C++ exceptions instead (docs/kernel-contract.md).
template <typename Run>
std::string run(Run &&call) {
    try {
        const rust::String result = call();
        return std::string(result.data(), result.size());
    } catch (const rust::error &error) {
        throw KernelError(error.what());
    }
}

} // namespace

std::unique_ptr<NgDocument> NgDocument::new_part() {
    auto impl = std::make_unique<Impl>();
    impl->document = mitcad::new_design_document();
    auto document = std::unique_ptr<NgDocument>(new NgDocument(std::move(impl)));
    document->workbench_ = QStringLiteral("part.solid");
    return document;
}

std::unique_ptr<NgDocument> NgDocument::new_product() {
    auto impl = std::make_unique<Impl>();
    impl->document = mitcad::new_document();
    auto document = std::unique_ptr<NgDocument>(new NgDocument(std::move(impl)));
    document->workbench_ = QStringLiteral("product.assembly");
    return document;
}

std::unique_ptr<NgDocument> NgDocument::open(const std::string &path) {
    if (trace) {
        trace(QStringLiteral("open %1").arg(QString::fromStdString(path)));
    }
    QElapsedTimer clock;   // where the time of opening a file goes, for the log
    clock.start();
    auto impl = std::make_unique<Impl>();
    // A drawing file: the model it names is read, with the drawings of the file in place of its own.
    const bool drawing = is_drawing_file(QString::fromStdString(path));
    QString model = QString::fromStdString(path);
    std::string drawings;
    if (drawing) {
        QString wrong;
        if (!read_drawing_file(QString::fromStdString(path), &model, &drawings, &wrong)) {
            throw KernelError(wrong.toStdString());
        }
    }
    try {
        impl->document = drawing ? mitcad::load_design_with_drawings(model.toStdString(), drawings) : mitcad::load_design(path);
    } catch (const rust::error &error) {
        // A file that is not there or cannot be read (a part a product links to has been moved): a refusal like any other, not a crash.
        throw KernelError(error.what());
    }
    auto document = std::unique_ptr<NgDocument>(new NgDocument(std::move(impl)));
    document->file_ = path;
    if (drawing) {
        document->model_ = model.toStdString();
    }
    const qint64 load_ms = clock.restart();
    // A design read from a file holds definitions only: every feature is `pending` and the
    // bodies are not there until the first recompute (the timeline query says so). Without it
    // the tree of a saved part had no bodies and the view nothing to show. A feature that fails
    // keeps its error in its own status, so a failed recompute is no reason not to open the file.
    try {
        document->command(R"({"cmd":"recompute"})");
    } catch (const KernelError &) {
    }
    const qint64 recompute_ms = clock.restart();
    // An assembly shows its parts as their files hold them now (classic CAD loads the parts' documents), not as they were when the
    // assembly was saved: a part saved after it, or changed by itself, comes in as it is.
    if (is_assembly_file(model)) {
        try {
            document->command(R"({"cmd":"update_link"})");
        } catch (const KernelError &) {
            // A part that cannot be read stays as the assembly last saw it (Desk finds a moved file).
        }
    }
    const qint64 links_ms = clock.restart();
    if (trace && load_ms + recompute_ms + links_ms >= 100) {
        trace(QStringLiteral("opened in %1 ms (read %2, recompute %3, links %4)").arg(load_ms + recompute_ms + links_ms).arg(load_ms).arg(recompute_ms).arg(links_ms));
    }
    // The recompute is not the user's change: a file just opened is not "modified" (no star, no question
    // when it is closed).
    try {
        document->command(R"({"cmd":"mark_saved"})");
    } catch (const KernelError &) {
    }
    document->impl_->document->rebase_model();
    if (drawing) {
        document->stamp_model();
    }
    // The workbench the file's kind names: a product for a product
    // file, Part Design for the part and the plain design file. The
    // file header will say it itself when the kernel carries metadata
    // (NgDocument.hpp, workbench_id).
    document->workbench_ =
        is_assembly_file(model)
            ? QStringLiteral("product.assembly")
            : QStringLiteral("part.solid");
    return document;
}

void NgDocument::stamp_model() {
    model_stamps_.clear();
    const QString model = QString::fromStdString(model_);
    if (model.isEmpty()) {
        return;
    }
    model_stamps_.insert(model, QFileInfo(model).lastModified());
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"components"})"))).object();
        for (const QJsonValue &value : answer.value(QStringLiteral("components")).toArray()) {
            const QString link = value.toObject().value(QStringLiteral("link")).toString();
            if (!link.isEmpty()) {
                const QString part = QFileInfo(model).absoluteDir().filePath(link);
                model_stamps_.insert(part, QFileInfo(part).lastModified());
            }
        }
    } catch (const KernelError &) {
    }
}

bool NgDocument::model_stale() const {
    for (auto it = model_stamps_.cbegin(); it != model_stamps_.cend(); ++it) {
        if (QFileInfo(it.key()).lastModified() != it.value()) {
            return true;
        }
    }
    return false;
}

bool NgDocument::reload_model(QString *error) {
    if (model_.empty()) {
        return true;
    }
    // Through a file of its own: the drawings as they are now, unsaved changes too, over the model as it is now.
    const QString temporary = QDir::temp().filePath(QStringLiteral("modeleta-reload-%1.mldrw").arg(QCoreApplication::applicationPid()));
    if (!write_drawing_file(temporary, QString::fromStdString(model_), drawings_json(), error)) {
        return false;
    }
    const bool unsaved = modified();
    bool done = false;
    try {
        std::unique_ptr<NgDocument> loaded = open(temporary.toStdString());
        impl_ = std::move(loaded->impl_);
        model_stamps_ = loaded->model_stamps_;
        dirty_ = unsaved;
        done = true;
    } catch (const KernelError &failure) {
        *error = QString::fromStdString(failure.what());
    }
    QFile::remove(temporary);
    return done;
}

bool NgDocument::attach_model(const QString &model, QString *error) {
    const std::string file = file_;
    if (!write_drawing_file(QString::fromStdString(file), model, drawings_json(), error)) {
        return false;
    }
    try {
        // Read anew and taken over in place: the sheets keep standing on this document.
        std::unique_ptr<NgDocument> loaded = open(file);
        impl_ = std::move(loaded->impl_);
        model_ = loaded->model_;
        model_stamps_ = loaded->model_stamps_;
        dirty_ = false;
        workbench_ = loaded->workbench_;
    } catch (const KernelError &failure) {
        *error = QString::fromStdString(failure.what());
        return false;
    }
    return true;
}

namespace {

// Whether a STEP file places parts into assemblies, read from its text: a large one then needs no trial import to find out
// (a mould of 500 MB took seven minutes per read).
bool step_has_assembly(const QString &path) {
    if (!path.endsWith(QLatin1String(".stp"), Qt::CaseInsensitive) && !path.endsWith(QLatin1String(".step"), Qt::CaseInsensitive)) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    static const QByteArray kPlacement = QByteArrayLiteral("NEXT_ASSEMBLY_USAGE_OCCURRENCE");
    QByteArray tail;
    while (!file.atEnd()) {
        const QByteArray chunk = tail + file.read(4 << 20);
        if (chunk.contains(kPlacement)) {
            return true;
        }
        tail = chunk.right(kPlacement.size() - 1);
    }
    return false;
}

}  // namespace

std::unique_ptr<NgDocument> NgDocument::import_file(const std::string &path) {
    const auto run_import = [&path](NgDocument &document, bool wrap) {
        QJsonObject command{{QStringLiteral("cmd"), QStringLiteral("import_file")},
                            {QStringLiteral("path"), QString::fromStdString(path)},
                            {QStringLiteral("structure"), QStringLiteral("components")},
                            {QStringLiteral("wrap"), wrap}};
        document.command(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString());
        try {
            document.command(R"({"cmd":"recompute"})");
        } catch (const KernelError &) {
        }
    };
    // The file's own top product is the product: without a wrapping component the STEP's structure stands directly under
    // the root, as classic CAD shows it.
    const auto as_assembly = [&path, &run_import] {
        std::unique_ptr<NgDocument> document = new_product();
        run_import(*document, false);
        document->workbench_ = QStringLiteral("product.assembly");
        document->apply_step_names(QString::fromStdString(path));
        document->fix_base(true);
        return document;
    };
    // A mesh is one body: straight into a part (a large one is read once).
    if (QFileInfo(QString::fromStdString(path)).suffix().compare(QLatin1String("stl"), Qt::CaseInsensitive) == 0) {
        std::unique_ptr<NgDocument> document = new_part();
        run_import(*document, false);
        document->workbench_ = QStringLiteral("part.solid");
        return document;
    }
    if (step_has_assembly(QString::fromStdString(path))) {
        return as_assembly();   // one read
    }
    // Not told by the file: try as an assembly, into a product, each component wrapped. More than one component: it is one.
    std::unique_ptr<NgDocument> document = new_product();
    run_import(*document, true);
    const QJsonObject answer =
        QJsonDocument::fromJson(QByteArray::fromStdString(document->query(R"({"query":"components"})"))).object();
    if (answer.value(QStringLiteral("components")).toArray().size() > 2) {   // the root and at least two
        return as_assembly();
    }
    // A single part: again, into a part, without the wrapping component.
    document = new_part();
    run_import(*document, false);
    document->workbench_ = QStringLiteral("part.solid");
    return document;
}

std::unique_ptr<NgDocument> NgDocument::import_cad(const std::string &path, QJsonObject *report) {
    const QString suffix = QFileInfo(QString::fromStdString(path)).suffix().toLower();
    QString command;
    bool assembly = false;
    if (suffix == QLatin1String("f3d") || suffix == QLatin1String("f3z")) {
        command = QStringLiteral("import_f3d");
    } else if (suffix == QLatin1String("ipt")) {
        command = QStringLiteral("import_ipt");
    } else if (suffix == QLatin1String("iam")) {
        command = QStringLiteral("import_iam");
        assembly = true;
    } else if (suffix == QLatin1String("fcstd")) {
        command = QStringLiteral("import_fcstd");
    } else if (suffix == QLatin1String("solidcraft") || suffix == QLatin1String("solvecraft") || suffix == QLatin1String("sc")) {
        command = QStringLiteral("import_solidcraft");
    } else {
        throw KernelError("not a design of another CAD system: " + path);
    }
    std::unique_ptr<NgDocument> document = assembly ? new_product() : new_part();
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(document->command(
                                   QJsonDocument(QJsonObject{{QStringLiteral("cmd"), command}, {QStringLiteral("path"), QString::fromStdString(path)}})
                                       .toJson(QJsonDocument::Compact).toStdString()))).object();
    try {
        document->command(R"({"cmd":"recompute"})");
    } catch (const KernelError &) {
    }
    document->workbench_ = assembly ? QStringLiteral("product.assembly") : QStringLiteral("part.solid");
    if (report != nullptr) {
        QJsonObject summary;
        for (const char *key : {"items", "counts", "notices", "bodies", "occurrences"}) {
            if (answer.contains(QLatin1String(key))) {
                summary.insert(QLatin1String(key), answer.value(QLatin1String(key)));
            }
        }
        *report = summary;
    }
    return document;
}

bool NgDocument::modified() const {
    if (dirty_) {
        return true;
    }
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                       const_cast<NgDocument *>(this)->query(R"({"query":"document"})")))
                                       .object();
        return answer.value(QStringLiteral("modified")).toBool();
    } catch (const KernelError &) {
        return false;
    }
}

QStringList NgDocument::top_occurrences(QString *fixed) const {
    QStringList uids;
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                   const_cast<NgDocument *>(this)->query(R"({"query":"components"})"))).object();
    for (const QJsonValue &value : answer.value(QStringLiteral("occurrences")).toArray()) {
        const QJsonObject occurrence = value.toObject();
        uids << occurrence.value(QStringLiteral("uid")).toString();
        if (fixed != nullptr && fixed->isEmpty() && occurrence.value(QStringLiteral("grounded")).toBool()) {
            *fixed = uids.last();
        }
    }
    return uids;
}

QString NgDocument::fix_base(bool nested) {
    QString top_name;
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"components"})"))).object();
        QSet<QString> done;   // a sub-assembly placed twice lists the same children
        const std::function<void(const QJsonArray &, bool)> level = [&](const QJsonArray &list, bool top) {
            bool fixed = list.isEmpty();
            for (const QJsonValue &value : list) {
                fixed = fixed || value.toObject().value(QStringLiteral("grounded")).toBool();
            }
            const QJsonObject first = list.isEmpty() ? QJsonObject() : list.first().toObject();
            const QString uid = first.value(QStringLiteral("uid")).toString();
            if (!fixed && !done.contains(uid)) {
                done.insert(uid);
                try {
                    command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ground_occurrence")}, {QStringLiteral("occurrence"), uid}})
                                .toJson(QJsonDocument::Compact).toStdString());
                    if (top) {
                        top_name = first.value(QStringLiteral("name")).toString();
                    }
                } catch (const KernelError &) {
                }
            }
            if (nested) {
                for (const QJsonValue &value : list) {
                    level(value.toObject().value(QStringLiteral("children")).toArray(), false);
                }
            }
        };
        level(answer.value(QStringLiteral("occurrences")).toArray(), true);
    } catch (const KernelError &) {
    }
    return top_name;
}

void NgDocument::apply_step_names(const QString &path) {
    // The kernel names the body of a one-solid part after the part; the file names the solid.
    const QHash<QString, QStringList> names = step_solid_names(path);
    if (names.isEmpty()) {
        return;
    }
    try {
        const QJsonObject components = QJsonDocument::fromJson(QByteArray::fromStdString(
                                           query(R"({"query":"components"})"))).object();
        QHash<QString, QString> component_name;   // uid -> the component's name
        for (const QJsonValue &value : components.value(QStringLiteral("components")).toArray()) {
            component_name.insert(value.toObject().value(QStringLiteral("uid")).toString(),
                                  value.toObject().value(QStringLiteral("name")).toString());
        }
        const QJsonDocument answer = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"bodies"})")));
        const QJsonArray bodies = answer.isArray() ? answer.array() : answer.object().value(QStringLiteral("bodies")).toArray();
        QHash<QString, QVector<QString>> by_component;   // component name -> its body uids, in order
        for (const QJsonValue &value : bodies) {
            const QJsonObject body = value.toObject();
            by_component[component_name.value(body.value(QStringLiteral("component")).toString(QStringLiteral("C0")))]
                .append(body.value(QStringLiteral("uid")).toString());
        }
        for (auto it = names.cbegin(); it != names.cend(); ++it) {
            const QVector<QString> uids = by_component.value(it.key());
            if (uids.size() != it.value().size()) {
                continue;   // the counts differ: the kernel left something out, so nothing is guessed
            }
            for (int i = 0; i < uids.size(); ++i) {
                command(QJsonDocument(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("rename_body")},
                                                  {QStringLiteral("uid"), uids.at(i)},
                                                  {QStringLiteral("name"), it.value().at(i)}})
                            .toJson(QJsonDocument::Compact).toStdString());
            }
        }
    } catch (const KernelError &) {
        // A name that cannot be given stays as the kernel made it.
    }
}

QString NgDocument::workbench_id() const {
    if (workbench_ != QStringLiteral("product.assembly")) {
        return workbench_;
    }
    try {
        const QJsonObject answer = QJsonDocument::fromJson(QByteArray::fromStdString(
                                       const_cast<NgDocument *>(this)->query(R"({"query":"components"})")))
                                       .object();
        const QString active = answer.value(QStringLiteral("active")).toString();
        if (active.isEmpty() || active == QLatin1String("C0")) {
            return workbench_;
        }
        // Is there a placement of the active component with placements below it?
        bool found = false;
        bool has_children = false;
        const auto walk = [&](auto &&self, const QJsonArray &nodes) -> void {
            for (const QJsonValue &value : nodes) {
                const QJsonObject node = value.toObject();
                if (node.value(QStringLiteral("component")).toString() == active) {
                    found = true;
                    has_children = has_children || !node.value(QStringLiteral("children")).toArray().isEmpty();
                }
                self(self, node.value(QStringLiteral("children")).toArray());
            }
        };
        walk(walk, answer.value(QStringLiteral("occurrences")).toArray());
        if (found && !has_children) {
            return QStringLiteral("part.solid");
        }
    } catch (const KernelError &) {
    }
    return workbench_;
}

std::function<QHash<QString, QString>(const NgDocument &)> NgDocument::names_to_give;

std::function<void()> NgDocument::after_command;
std::function<void(const std::string &)> NgDocument::before_command;

std::function<void(const QString &)> NgDocument::trace;

std::string NgDocument::command(const std::string &json) {
    struct Tell {
        ~Tell() {
            if (NgDocument::after_command) {
                NgDocument::after_command();
            }
        }
    } tell;
    if (before_command) {
        before_command(json);
    }
    return named_command(json);
}

std::string NgDocument::named_command(const std::string &json) {
    const QString kind = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object().value(QStringLiteral("cmd")).toString();
    // Commands that make no feature, and the sketcher's own (which come in streams), name nothing.
    const bool sketching = (kind.startsWith(QLatin1String("sketch.")) && kind != QLatin1String("sketch.create"))
                           || (kind.startsWith(QLatin1String("sketch3d.")) && kind != QLatin1String("sketch3d.create"));
    static const QStringList kept{QStringLiteral("undo"), QStringLiteral("redo"), QStringLiteral("merge_undo"), QStringLiteral("set_marker"),
                                  QStringLiteral("rename_feature"), QStringLiteral("recompute"), QStringLiteral("mark_saved")};
    if (!names_to_give || sketching || kept.contains(kind)) {
        return run_command(json);
    }
    const auto document_state = [this] { return QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"document"})"))).object(); };
    const auto send = [this](const QJsonObject &command) {
        const std::string text = QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString();
        return run([&] { return impl_->document->command(text); });
    };
    const int depth = document_state().value(QStringLiteral("undo_depth")).toInt();
    const auto give = [&] {
        const QHash<QString, QString> names = names_to_give(*this);
        for (auto it = names.cbegin(); it != names.cend(); ++it) {
            try {
                send({{QStringLiteral("cmd"), QStringLiteral("rename_feature")}, {QStringLiteral("uid"), it.key()}, {QStringLiteral("name"), it.value()}});
            } catch (const KernelError &) {
                // a name the kernel will not take: the feature keeps its own
            }
        }
    };
    const auto merge = [&](const QString &label) {
        if (document_state().value(QStringLiteral("undo_depth")).toInt() > depth + 1) {
            try {
                send({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth}, {QStringLiteral("label"), label}});
            } catch (const KernelError &) {
            }
        }
    };
    give();   // what an older file holds without names, before the command can change their order or number
    const int named = document_state().value(QStringLiteral("undo_depth")).toInt();
    std::string answer;
    try {
        answer = run_command(json);
    } catch (const KernelError &) {
        while (document_state().value(QStringLiteral("undo_depth")).toInt() > depth) {
            send({{QStringLiteral("cmd"), QStringLiteral("undo")}});
        }
        throw;
    }
    const QJsonObject after = document_state();
    if (after.value(QStringLiteral("undo_depth")).toInt() > named) {   // the command was a step of its own
        const QString label = after.value(QStringLiteral("undo")).toString();
        give();
        merge(label.isEmpty() ? QStringLiteral("Change") : label);
    } else if (named > depth) {
        merge(QStringLiteral("Name Features"));
    }
    return answer;
}

std::string NgDocument::run_command(const std::string &json) {
    if (!trace) {
        return send_command(json);
    }
    // (written before it runs: a command that never returns is the last line)
    trace(QStringLiteral("command %1").arg(QString::fromStdString(json)));
    try {
        const std::string answer = send_command(json);
        const QString failed = QJsonDocument::fromJson(QByteArray::fromStdString(answer)).object().value(QStringLiteral("error")).toString();
        if (!failed.isEmpty()) {
            trace(QStringLiteral("  failed: %1").arg(failed));
        }
        return answer;
    } catch (const KernelError &error) {
        trace(QStringLiteral("  refused: %1").arg(QString::fromStdString(error.what()).section(QStringLiteral("\n[placed:"), 0, 0)));
        throw;
    }
}

std::string NgDocument::send_command(const std::string &json) {
    if (qEnvironmentVariableIsSet("CADCAT_COMMAND_LOG")) {
        // Diagnostics: every command the window sends to the kernel.
        QFile log(qEnvironmentVariable("CADCAT_COMMAND_LOG"));
        if (log.open(QIODevice::Append | QIODevice::Text)) {
            log.write(QByteArray::fromStdString(json) + QByteArray(1, 0x0a));
        }
    }
    const QJsonObject sent = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
    if (sent.value(QStringLiteral("cmd")).toString() == QLatin1String("edit_feature")) {
        return edit_with_room(json, sent.value(QStringLiteral("uid")).toString(), sent.value(QStringLiteral("def")).toObject());
    }
    return run([&] { return impl_->document->command(json); });
}

std::string NgDocument::edit_with_room(const std::string &json, const QString &uid, const QJsonObject &def) {
    const auto send = [this](const QJsonObject &command) {
        const std::string text = QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString();
        return run([&] { return impl_->document->command(text); });
    };
    const auto ask = [this](const QJsonObject &what) {
        return QJsonDocument::fromJson(QByteArray::fromStdString(query(QJsonDocument(what).toJson(QJsonDocument::Compact).toStdString()))).object();
    };
    const auto plain = [&] { return run([&] { return impl_->document->command(json); }); };   // (no naming here: the caller does it)

    // What has to move: what the new definition refers to, directly or through others, and stands after the feature.
    QList<QString> needed;
    int depth = 0;
    try {
        const auto positions = [&] {
            QHash<QString, int> at;
            const QJsonArray features = ask({{QStringLiteral("query"), QStringLiteral("timeline")}}).value(QStringLiteral("features")).toArray();
            for (int i = 0; i < features.size(); ++i) {
                at.insert(features.at(i).toObject().value(QStringLiteral("uid")).toString(), i);
            }
            return at;
        };
        const QHash<QString, int> at = positions();
        if (!at.contains(uid)) {
            return plain();
        }
        const auto references = [&](const QJsonObject &definition) {
            return ask({{QStringLiteral("query"), QStringLiteral("feature_references")}, {QStringLiteral("def"), definition}})
                .value(QStringLiteral("features")).toArray();
        };
        const auto feature = [&](const QString &id) { return ask({{QStringLiteral("query"), QStringLiteral("feature")}, {QStringLiteral("uid"), id}}); };
        QSet<QString> seen;
        bool movable = true;
        const auto need = [&](auto &&self, const QString &id) -> void {
            if (id == uid || seen.contains(id) || !at.contains(id) || at.value(id) < at.value(uid)) {
                return;
            }
            seen.insert(id);
            const QJsonObject made = feature(id);
            const QString type = made.value(QStringLiteral("type")).toString();
            movable = movable && (is_wire_element(type) || type == QLatin1String("coordinate_system") || type == QLatin1String("sketch"));
            for (const QJsonValue &on : references(made.value(QStringLiteral("def")).toObject())) {
                if (on.toString() == uid) {
                    throw KernelError((made.value(QStringLiteral("name")).toString() + QStringLiteral(" is built on ")
                                       + feature(uid).value(QStringLiteral("name")).toString() + QStringLiteral(", so it cannot be used by it"))
                                          .toStdString());
                }
                self(self, on.toString());
            }
            needed.append(id);
        };
        for (const QJsonValue &on : references(def)) {
            need(need, on.toString());
        }
        if (needed.isEmpty() || !movable) {
            return plain();
        }
        std::sort(needed.begin(), needed.end(), [&at](const QString &a, const QString &b) { return at.value(a) < at.value(b); });
        depth = ask({{QStringLiteral("query"), QStringLiteral("document")}}).value(QStringLiteral("undo_depth")).toInt();
        for (const QString &id : needed) {
            // just before the feature, after what moved there already: their order among themselves stays
            send({{QStringLiteral("cmd"), QStringLiteral("reorder_feature")}, {QStringLiteral("uid"), id}, {QStringLiteral("index"), positions().value(uid)}});
        }
    } catch (const KernelError &error) {
        if (QString::fromStdString(error.what()).contains(QLatin1String("is built on"))) {
            throw;
        }
        needed.clear();   // no room to be made: the edit says what stands against it
    }

    const auto take_back = [&] {
        while (ask({{QStringLiteral("query"), QStringLiteral("document")}}).value(QStringLiteral("undo_depth")).toInt() > depth) {
            send({{QStringLiteral("cmd"), QStringLiteral("undo")}});
        }
    };
    if (needed.isEmpty()) {
        return plain();
    }
    try {
        const std::string answer = plain();
        send({{QStringLiteral("cmd"), QStringLiteral("merge_undo")}, {QStringLiteral("depth"), depth}, {QStringLiteral("label"), QStringLiteral("Edit Feature")}});
        return answer;
    } catch (const KernelError &) {
        take_back();
        throw;
    }
}

std::string NgDocument::query(const std::string &json) const {
    return run([&] { return impl_->document->query(json); });
}

QJsonObject NgDocument::edge_reference(const QString &body, const QString &edge, const QStringList &ends) const {
    QJsonObject reference{{QStringLiteral("body"), body}, {QStringLiteral("edge"), edge}};
    if (ends.size() == 2) {
        reference.insert(QStringLiteral("ends"), QJsonArray::fromStringList(ends));
    }
    const QJsonObject hint = round_hint(body, edge);
    if (!hint.isEmpty()) {
        reference.insert(QStringLiteral("round"), hint);
    }
    return reference;
}

QJsonObject NgDocument::round_hint(const QString &body, const QString &edge) const {
    try {
        const auto ask = [&](const QString &what) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(query(QStringLiteral(R"({"query":"%1","body":"%2","geometry":true})").arg(what, body).toStdString()))).array();
        };
        QJsonObject curve;
        for (const QJsonValue &value : ask(QStringLiteral("edges"))) {
            if (value.toObject().value(QStringLiteral("name")).toString() == edge) {
                curve = value.toObject();
            }
        }
        if (curve.value(QStringLiteral("curve")).toString() != QLatin1String("circle")) {
            return {};
        }
        const auto vec = [](const QJsonValue &value) {
            const QJsonArray a = value.toArray();
            return std::array<double, 3>{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()};
        };
        const auto dot = [](const std::array<double, 3> &a, const std::array<double, 3> &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto minus = [](const std::array<double, 3> &a, const std::array<double, 3> &b) { return std::array<double, 3>{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
        const auto cross = [](const std::array<double, 3> &a, const std::array<double, 3> &b) {
            return std::array<double, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        };
        // The plane face of the edge: its normal tells which way round the circle runs.
        QString name = edge.mid(2);   // E{A|B} or E{A|B}#k -> A|B
        const int repeat = name.lastIndexOf(QStringLiteral("}#"));
        name = repeat >= 0 ? name.left(repeat) : name.chopped(1);
        const QStringList faces = name.split(QLatin1Char('|'));
        std::array<double, 3> plane{};
        bool found = false;
        for (const QJsonValue &value : ask(QStringLiteral("faces"))) {
            const QJsonObject face = value.toObject();
            if (face.value(QStringLiteral("surface")).toString() != QLatin1String("plane")) {
                continue;
            }
            for (const QJsonValue &each : face.value(QStringLiteral("names")).toArray()) {
                if (faces.contains(each.toString()) && !found) {
                    plane = vec(face.value(QStringLiteral("normal")));
                    found = true;
                }
            }
        }
        if (!found) {
            return {};
        }
        const std::array<double, 3> normal = vec(curve.value(QStringLiteral("normal"))), center = vec(curve.value(QStringLiteral("center")));
        const bool flip = dot(normal, plane) < 0.0;
        // The reference direction of the kernel (the same as in the path's rebuilding): the model's x projected on the circle's plane.
        std::array<double, 3> n = flip ? std::array<double, 3>{-plane[0], -plane[1], -plane[2]} : plane;
        const double length = std::sqrt(dot(n, n));
        for (double &c : n) {
            c /= length;
        }
        std::array<double, 3> x{1.0 - n[0] * n[0], -n[0] * n[1], -n[0] * n[2]};
        if (std::sqrt(dot(x, x)) < 1e-6) {
            x = {-n[1] * n[0], 1.0 - n[1] * n[1], -n[1] * n[2]};
        }
        const double xl = std::sqrt(dot(x, x));
        for (double &c : x) {
            c /= xl;
        }
        const std::array<double, 3> y = cross(n, x);
        const std::array<double, 3> from = minus(vec(curve.value(QStringLiteral("start"))), center), to = minus(vec(curve.value(QStringLiteral("end"))), center);
        const double start = std::atan2(dot(from, y), dot(from, x));
        double sweep = std::atan2(dot(to, y), dot(to, x)) - start;
        while (sweep <= 1e-9) {
            sweep += 2.0 * M_PI;
        }
        const double chord = std::sqrt(dot(minus(vec(curve.value(QStringLiteral("start"))), vec(curve.value(QStringLiteral("end")))), minus(vec(curve.value(QStringLiteral("start"))), vec(curve.value(QStringLiteral("end"))))));
        if (chord < 1e-7) {
            sweep = 2.0 * M_PI;   // start and end are one point: a whole circle
        }
        QJsonObject hint{{QStringLiteral("start"), start}, {QStringLiteral("sweep"), sweep}};
        if (flip) {
            hint.insert(QStringLiteral("flip"), true);
        }
        return hint;
    } catch (const std::exception &) {
        return {};
    }
}

std::string NgDocument::preview(const std::string &json) {
    const std::string report = run([&] { return impl_->document->preview(json); });
    impl_->document->clear_preview();
    return report;
}

namespace {

// The `bodies` query answers an array or an object holding one.
QJsonArray bodies_json_of(const std::string &answer) {
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromStdString(answer));
    return document.isArray() ? document.array() : document.object().value(QStringLiteral("bodies")).toArray();
}

} // namespace

std::vector<NgBody> NgDocument::shown_bodies(bool hidden_only) const {
    // The hidden space asks for the hidden pieces too: each with the placement its occurrence puts it at (added without one
    // they jumped to the origin).
    const QByteArray answer = QByteArray::fromStdString(query(hidden_only ? R"({"query":"instances","hidden":true})" : R"({"query":"instances"})"));
    const QJsonArray instances = QJsonDocument::fromJson(answer).array();

    // The bodies the kernel keeps as transparent (the Graphic tab of Properties), and the colours of those that have any.
    std::set<std::string> transparent;
    const QJsonArray all_bodies = bodies_json_of(query(R"({"query":"bodies"})"));
    for (const QJsonValue &value : all_bodies) {
        if (value.toObject().value(QStringLiteral("transparent")).toBool(false)) {
            transparent.insert(value.toObject().value(QStringLiteral("uid")).toString().toStdString());
        }
    }
    QHash<QString, QJsonObject> coloured;
    for (const QJsonValue &value : all_bodies) {
        const QJsonObject row = value.toObject();
        if (row.contains(QStringLiteral("appearance")) || row.contains(QStringLiteral("face_appearances"))) {
            coloured.insert(row.value(QStringLiteral("uid")).toString(), row);
        }
    }
    QHash<QString, std::array<double, 3>> colour_of;   // by the appearance's id
    if (!coloured.isEmpty()) {
        for (const QJsonValue &value : QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"appearances"})"))).array()) {
            const QJsonArray rgb = value.toObject().value(QStringLiteral("base_color")).toArray();
            if (rgb.size() == 3) {
                colour_of.insert(value.toObject().value(QStringLiteral("id")).toString(), {rgb.at(0).toDouble(), rgb.at(1).toDouble(), rgb.at(2).toDouble()});
            }
        }
    }

    // The hidden space: the kernel's instances leave a hidden body out, so the bodies it lists as not visible are added (placed where they were made).
    QJsonArray source = instances;
    if (hidden_only) {
        QSet<QString> have;
        for (const QJsonValue &value : instances) {
            have.insert(value.toObject().value(QStringLiteral("body")).toString());
        }
        for (const QJsonValue &value : bodies_json_of(query(R"({"query":"bodies"})"))) {
            const QJsonObject row = value.toObject();
            if (!row.value(QStringLiteral("visible")).toBool(true) && !have.contains(row.value(QStringLiteral("uid")).toString())) {
                source.append(QJsonObject{{"body", row.value(QStringLiteral("uid")).toString()}, {"name", row.value(QStringLiteral("name")).toString()}, {"visible", false}});
            }
        }
    }
    std::vector<NgBody> bodies;
    std::set<std::string> shown;
    for (const QJsonValue &value : source) {
        const QJsonObject instance = value.toObject();
        if (instance.value(QStringLiteral("visible")).toBool(true) == hidden_only) {
            continue;
        }
        const std::string uid = instance.value(QStringLiteral("body")).toString().toStdString();
        const std::string occurrence = instance.value(QStringLiteral("occurrence")).toString().toStdString();
        if (uid.empty() || !shown.insert(uid + '|' + occurrence).second) {
            continue;
        }
        const std::shared_ptr<mitcad::geometry::Shape> shape = impl_->document->body_shape(uid);
        if (shape == nullptr) {
            continue;   // a body without geometry: planes, axes, points
        }
        NgBody body;
        body.uid = uid;
        body.occurrence = occurrence;
        QStringList steps;
        for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
            steps << step.toString();
        }
        body.path = steps.join(QLatin1Char('/')).toStdString();
        body.name = instance.value(QStringLiteral("name")).toString().toStdString();
        body.shape = shape;
        body.transparent = transparent.count(uid) > 0;
        if (const auto row = coloured.constFind(QString::fromStdString(uid)); row != coloured.constEnd()) {
            if (const auto found = colour_of.constFind(row->value(QStringLiteral("appearance")).toString()); found != colour_of.constEnd()) {
                body.color = *found;
            }
            for (const QJsonValue &value : row->value(QStringLiteral("face_appearances")).toArray()) {
                const auto found = colour_of.constFind(value.toObject().value(QStringLiteral("appearance")).toString());
                if (found == colour_of.constEnd()) {
                    continue;
                }
                for (const QJsonValue &face : value.toObject().value(QStringLiteral("faces")).toArray()) {
                    body.face_colors[face.toString().toStdString()] = *found;
                }
            }
        }
        if (body.transparent) {
            // The level the user chose is the body's property Graphic / Transparency (1 to 100).
            try {
                const QJsonObject props = QJsonDocument::fromJson(QByteArray::fromStdString(
                    query(QStringLiteral(R"({"query":"property_sets","body":"%1"})").arg(QString::fromStdString(uid)).toUtf8().constData()))).object();
                for (const QJsonValue &level : props.value(QStringLiteral("levels")).toArray()) {
                    for (const QJsonValue &set : level.toObject().value(QStringLiteral("sets")).toArray()) {
                        if (set.toObject().value(QStringLiteral("name")).toString().compare(QLatin1String("Graphic"), Qt::CaseInsensitive) != 0) {
                            continue;
                        }
                        for (const QJsonValue &property : set.toObject().value(QStringLiteral("properties")).toArray()) {
                            if (property.toObject().value(QStringLiteral("key")).toString().compare(QLatin1String("Transparency"), Qt::CaseInsensitive) == 0) {
                                body.transparency = qBound(1.0, property.toObject().value(QStringLiteral("value")).toDouble(), 100.0) / 100.0;
                            }
                        }
                    }
                }
            } catch (const KernelError &) {
            }
        }
        body.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

        // The placed body's matrix: 3 or 4 rows of 4 (commands.md, the
        // instances query); anything else stays the identity.
        const QJsonArray rows = instance.value(QStringLiteral("transform")).toArray();
        if (rows.size() >= 3) {
            for (int row = 0; row < 3; ++row) {
                const QJsonArray values = rows.at(row).toArray();
                if (values.size() != 4) {
                    body.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                    break;
                }
                for (int column = 0; column < 4; ++column) {
                    body.transform[size_t(row) * 4 + size_t(column)] = values.at(column).toDouble();
                }
            }
        }
        bodies.push_back(std::move(body));
    }
    return bodies;
}

namespace {

using Matrix = std::array<double, 16>;   // row-major 4x4

Matrix identity_matrix() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

Matrix matrix_of(const QJsonArray &rows) {
    Matrix m = identity_matrix();
    if (rows.size() < 3) {
        return m;
    }
    for (int row = 0; row < 3; ++row) {
        const QJsonArray values = rows.at(row).toArray();
        if (values.size() != 4) {
            return identity_matrix();
        }
        for (int column = 0; column < 4; ++column) {
            m[size_t(row) * 4 + size_t(column)] = values.at(column).toDouble();
        }
    }
    return m;
}

Matrix multiply(const Matrix &a, const Matrix &b) {
    Matrix out{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) {
                sum += a[size_t(i) * 4 + size_t(k)] * b[size_t(k) * 4 + size_t(j)];
            }
            out[size_t(i) * 4 + size_t(j)] = sum;
        }
    }
    return out;
}

// The inverse of a placement: a rotation and a translation.
Matrix inverse_of(const Matrix &m) {
    Matrix out = identity_matrix();
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            out[size_t(i) * 4 + size_t(j)] = m[size_t(j) * 4 + size_t(i)];   // R transposed
        }
    }
    for (int i = 0; i < 3; ++i) {
        out[size_t(i) * 4 + 3] = -(out[size_t(i) * 4 + 0] * m[3] + out[size_t(i) * 4 + 1] * m[7] + out[size_t(i) * 4 + 2] * m[11]);
    }
    return out;
}

} // namespace

namespace {

// Is this instance the part's (or inside it)? By the component, by the occurrence on its path, or by the name of its body.
bool is_part(const QJsonObject &instance, const NgPartRef &part) {
    if (!part.component.empty() && instance.value(QStringLiteral("component")).toString() == QString::fromStdString(part.component)) {
        return true;
    }
    if (!part.occurrence.empty()) {
        for (const QJsonValue &step : instance.value(QStringLiteral("path")).toArray()) {
            if (step.toString() == QString::fromStdString(part.occurrence)) {
                return true;
            }
        }
    }
    const std::string name = instance.value(QStringLiteral("name")).toString().toStdString();
    for (const std::string &wanted : part.body_names) {
        if (!wanted.empty() && wanted == name) {
            return true;
        }
    }
    return false;
}

} // namespace

std::array<double, 16> NgDocument::placement_of(const NgPartRef &part) const {
    const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"instances"})"))).array();
    for (const QJsonValue &value : instances) {
        if (is_part(value.toObject(), part)) {
            return matrix_of(value.toObject().value(QStringLiteral("transform")).toArray());
        }
    }
    return identity_matrix();
}

std::array<double, 16> NgDocument::placement_between(const NgPartRef &edited, const NgPartRef &source) const {
    return multiply(inverse_of(placement_of(edited)), placement_of(source));
}

std::vector<NgBody> NgDocument::bodies_around_flags(const std::vector<bool> &skip, const std::array<double, 16> &frame) const {
    const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"instances"})"))).array();
    const Matrix back = inverse_of(frame);
    std::vector<NgBody> around;
    size_t index = 0;   // among the visible instances
    for (const QJsonValue &value : instances) {
        const QJsonObject instance = value.toObject();
        if (!instance.value(QStringLiteral("visible")).toBool(true)) {
            continue;
        }
        const size_t at = index++;
        if (at < skip.size() && skip[at]) {
            continue;
        }
        const std::string uid = instance.value(QStringLiteral("body")).toString().toStdString();
        const std::shared_ptr<mitcad::geometry::Shape> shape = uid.empty() ? nullptr : impl_->document->body_shape(uid);
        if (shape == nullptr) {
            continue;
        }
        NgBody body;
        body.uid = uid + "@" + instance.value(QStringLiteral("occurrence")).toString().toStdString();
        body.name = instance.value(QStringLiteral("name")).toString().toStdString();
        body.shape = shape;
        body.transform = multiply(back, matrix_of(instance.value(QStringLiteral("transform")).toArray()));
        around.push_back(std::move(body));
    }
    return around;
}

std::vector<NgBody> NgDocument::bodies_around(const NgPartRef &edited) const {
    const QJsonArray instances = QJsonDocument::fromJson(QByteArray::fromStdString(query(R"({"query":"instances"})"))).array();
    const Matrix back = inverse_of(placement_of(edited));
    std::vector<NgBody> around;
    for (const QJsonValue &value : instances) {
        const QJsonObject instance = value.toObject();
        if (!instance.value(QStringLiteral("visible")).toBool(true) || is_part(instance, edited)) {
            continue;
        }
        const std::string uid = instance.value(QStringLiteral("body")).toString().toStdString();
        const std::shared_ptr<mitcad::geometry::Shape> shape = uid.empty() ? nullptr : impl_->document->body_shape(uid);
        if (shape == nullptr) {
            continue;
        }
        NgBody body;
        body.uid = uid + "@" + instance.value(QStringLiteral("occurrence")).toString().toStdString();
        body.name = instance.value(QStringLiteral("name")).toString().toStdString();
        body.shape = shape;
        body.transform = multiply(back, matrix_of(instance.value(QStringLiteral("transform")).toArray()));
        around.push_back(std::move(body));
    }
    return around;
}

std::string NgDocument::save_as(const std::string &path) {
    if (trace) {
        trace(QStringLiteral("save %1").arg(QString::fromStdString(path)));
    }
    std::string report;
    if (is_drawing_file(QString::fromStdString(path))) {
        // Only the drawings are written; a document that was no drawing file keeps naming itself as the model.
        const QString model = QString::fromStdString(drawing_file() ? model_ : file_);
        QString wrong;
        if ((!drawing_file() && model.isEmpty()) || !write_drawing_file(QString::fromStdString(path), model, drawings_json(), &wrong)) {
            throw KernelError(wrong.isEmpty() ? std::string("save the model before its drawing") : wrong.toStdString());
        }
        model_ = model.toStdString();
    } else {
        report = run([&] { return impl_->document->save_design(path, "auto"); });
        model_.clear();
    }
    file_ = path;
    // The file is what the design is now: it is no longer "modified" (the kernel's save leaves that flag as it was, so the window asked
    // whether to save a design that had just been saved).
    try {
        command(R"({"cmd":"mark_saved"})");
    } catch (const KernelError &) {
    }
    dirty_ = false;
    return report;
}

bool NgDocument::model_changed() const {
    return impl_->document->model_changed();
}

std::string NgDocument::drawings_json() const {
    return static_cast<std::string>(impl_->document->drawings_json());
}

int NgDocument::merge_drawings(const std::string &json) {
    int count = 0;
    run([&] {
        count = static_cast<int>(impl_->document->merge_drawings(json));
        return rust::String();
    });
    return count;
}

bool NgDocument::write_drawing_file(const QString &path, const QString &model, const std::string &drawings, QString *error) {
    const QJsonDocument list = QJsonDocument::fromJson(QByteArray::fromStdString(drawings));
    const QJsonObject content{{QStringLiteral("modeleta_drawing"), 1},
                              {QStringLiteral("model"), model.isEmpty() ? QString() : QDir(QFileInfo(path).absolutePath()).relativeFilePath(model)},
                              {QStringLiteral("drawings"), list.array()}};
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(content).toJson(QJsonDocument::Compact)) < 0 || !file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

bool NgDocument::read_drawing_file(const QString &path, QString *model, std::string *drawings, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    const QJsonObject content = QJsonDocument::fromJson(file.readAll()).object();
    const QString named = content.value(QStringLiteral("model")).toString();
    if (content.value(QStringLiteral("modeleta_drawing")).toInt() != 1 || !content.contains(QStringLiteral("model"))) {
        *error = QCoreApplication::translate("cadcat", "The file is not a drawing.");
        return false;
    }
    *model = named.isEmpty() ? QString() : QDir::cleanPath(QDir(QFileInfo(path).absolutePath()).absoluteFilePath(named));
    *drawings = QJsonDocument(content.value(QStringLiteral("drawings")).toArray()).toJson(QJsonDocument::Compact).toStdString();
    return true;
}

} // namespace cadcat
