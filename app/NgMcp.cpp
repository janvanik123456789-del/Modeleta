// SPDX-License-Identifier: MIT
//
// Modeleta's tools for an AI assistant, without a window: an MCP server on stdin and stdout (Mitcad's, core/mcp) that opens, reads and
// changes designs and exports them, inside one folder. An assistant starts it itself:
//
//   modeleta-mcp --workspace <folder> [--read-only]

#include "mitcad_bridge/lib.h"

#include <rust/cxx.h>

#include <QCoreApplication>
#include <QDir>
#include <QStringList>

#include <cstdio>

int main(int argc, char **argv) {
    const QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();   // as Unicode, whatever the system's code page
    QString workspace;
    bool read_only = false;
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments.at(i) == QLatin1String("--workspace") && i + 1 < arguments.size()) {
            workspace = arguments.at(++i);
        } else if (arguments.at(i) == QLatin1String("--read-only")) {
            read_only = true;
        } else {
            workspace.clear();
            break;
        }
    }
    if (workspace.isEmpty() || !QDir(workspace).exists()) {
        std::fprintf(stderr, "usage: modeleta-mcp --workspace <existing folder> [--read-only]\n");
        return 2;
    }
    const std::string folder = QDir(workspace).absolutePath().toStdString();
    try {
        mitcad::run_mcp(folder, read_only, 0.0);
    } catch (const rust::error &error) {
        std::fprintf(stderr, "modeleta-mcp: %s\n", error.what());
        return 1;
    }
    return 0;
}
