// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"

#include <QSet>
#include <QString>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QAction;
class QLabel;
class QScrollArea;
class QToolButton;
class QVBoxLayout;
QT_END_NAMESPACE

namespace PrimProperties { struct Section; struct Entry; }

// The Properties dock: an Isaac-Sim-style inspector for the selected prim
// (Doc/Property-Dock.png is the reference). Collapsible sections come from
// the Qt-free PrimProperties layer (see Properties/PrimProperties.h); every
// edit is emitted as a request so MainWindow can run it through the
// registered "attr.set" / "attr.clear" commands, i.e. onto the shared
// undo/redo stack. The dock itself never touches the stage for editing.
//
// It only holds a stage reference and a path - no UsdPrim or attribute
// handles - and rebuilds its rows from scratch on every refresh, exactly
// like UsdStageModel drops its nodes on ObjectsChanged.
class PropertyDock : public QWidget
{
    Q_OBJECT

public:
    explicit PropertyDock(QWidget* parent = nullptr);

    // Document switched (open/new/undo can swap the stage). Keeps the prim
    // path; the prim just disappears from the UI when the new stage lacks it.
    void setStage(const pxr::UsdStageRefPtr& stage);

    // Show this prim; an empty path shows the empty state. MainWindow feeds
    // this from SelectionManager (first selected prim in this v1).
    void setPrimPath(const pxr::SdfPath& path);

    // How many prims the selection holds; >1 shows a hint in the header.
    void setSelectionCount(int count);

Q_SIGNALS:
    // Commit an authored value: MainWindow runs
    // "attr.set <primPath> <attrName> <valueText> <typeName>".
    void attrSetRequested(const QString& primPath, const QString& attrName,
                          const QString& valueText, const QString& typeName);
    // Drop the authored opinion: MainWindow runs "attr.clear <path> <name>".
    void attrClearRequested(const QString& primPath, const QString& attrName);
    // Add-menu entries: MainWindow runs "reference.add"/"payload.add"
    // "<path> <assetPath>" and "xform.add <path> <opType>". Stage up-axis
    // edits reuse attrSetRequested on the default prim ("upAxis", token).
    void referenceAddRequested(const QString& primPath, const QString& assetPath);
    void payloadAddRequested(const QString& primPath, const QString& assetPath);
    void xformAddRequested(const QString& primPath, const QString& opType);

private:
    // Rebuild is coalesced: several refresh triggers in one event-loop turn
    // (command + selection + history) collapse into one rebuild, and editors
    // are never destroyed in the middle of their own commit signal.
    void scheduleRebuild();
    void rebuild();

    QWidget* makeHeader();
    QWidget* makeSection(const PrimProperties::Section& section);
    QWidget* makeRow(const QString& pathText, const PrimProperties::Entry& entry);
    void promptAddAttribute();
    // QFileDialog helper for the Reference/Payload entries; returns the
    // selected path with '/' separators, empty when cancelled.
    QString promptAssetPath(const QString& title);
    // Grey out the prim-dependent Add-menu entries when no prim is shown.
    void updateAddMenuState();

    pxr::UsdStageRefPtr stage_;
    pxr::SdfPath path_;
    int selectionCount_ = 0;

    QVBoxLayout* outerLayout_ = nullptr; // header + scroll area
    QScrollArea* scroll_ = nullptr;
    QWidget* content_ = nullptr;         // replaced on every rebuild

    // "+ Add" menu; enabled-state tracks whether a prim is shown.
    QAction* actAttribute_ = nullptr;
    QAction* actReference_ = nullptr;
    QAction* actPayload_ = nullptr;
    QAction* actStage_ = nullptr;    // "Stage" submenu entry
    QAction* actXform_ = nullptr;    // "TransformOp" submenu entry
    // Section titles the user collapsed; survives rebuilds within a session.
    QSet<QString> collapsed_;
    bool rebuildPending_ = false;
};
