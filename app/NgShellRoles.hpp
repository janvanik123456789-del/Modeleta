// SPDX-License-Identifier: MIT
#pragma once

// Shared by NgShell.cpp and NgShellDebug.cpp.

#include <Qt>

namespace cadcat {

// What a specification-tree item holds for the context menu: root of
// the document, one of the part's origin datum planes (the classic three,
// a picture of the kernel's plane references, no kernel object of its
// own), the part's Axis Systems folder - only when the part has axis
// systems - a timeline
// feature, a body, or - in a product window's tree - an occurrence of a
// component and the component's own row under it (P3+).
enum TreeRole {
    KindRole = Qt::UserRole,        // "root", "datum", "axis_folder", "feature", "body", "occurrence", "component"
    UidRole,                        // the kernel's uid ("" for the root and datums)
    SuppressedRole,                 // a suppressed feature
    ComponentRole,                  // occurrence/component: the component's uid
    ComponentNameRole,              // occurrence/component: the component's own name
    LinkRole,                       // occurrence/component: its linked file, "" if internal
    PlaneRole,                      // datum: the kernel plane reference ("yz"...)
    SketchItemRole,                 // a row of a sketch: "<sketch uid>/<entity or constraint id>"
    ContextKeyRole,                 // a row inside another part of an assembly: how the 3D view names it ("ctx:<file>|<uid>", "ctxbody:<name>")
    AssemblyTopRole = Qt::UserRole + 40,   // a row of an assembly's tree: the placement at the top it belongs to
    AssemblyBodiesRole,                    // and the assembly's bodies it stands for
};

} // namespace cadcat
