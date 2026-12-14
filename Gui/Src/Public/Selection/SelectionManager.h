#ifndef USDSTUDIO_SELECTIONMANAGER_H
#define USDSTUDIO_SELECTIONMANAGER_H

#include "pxr/base/tf/hash.h"
#include "pxr/pxr.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/stage.h"

#include <QObject>

#include <unordered_set>

// Single source of truth for the prims the user (tree, viewport picking, or
// a 'usdstudio.gui' python script) has selected. The selection is an
// arbitrary set of stage locations held as SdfPath: ordered by insertion,
// deduplicated, and pruned to prims that exist on the bound stage.
//
// Views (SceneTreeView rows, Hydra viewport highlight) *subscribe* to
// selectionChanged and *write* through the setters; MainWindow wires the two
// directions with a small guard so a view updating the manager does not echo
// back into the same view.
class SelectionManager : public QObject
{
    Q_OBJECT
public:
    explicit SelectionManager(QObject* parent = nullptr);

    // The stage paths are validated against; empty = no validation (nothing
    // prunes until a stage is bound). Called on every document/stage change;
    // selected prims that no longer exist are dropped.
    void setStage(const pxr::UsdStageRefPtr& stage);
    pxr::UsdStageRefPtr stage() const { return _stage; }

    const pxr::SdfPathVector& selected() const { return _selected; }
    bool isSelected(const pxr::SdfPath& path) const;
    bool isEmpty() const { return _selected.empty(); }
    int count() const { return static_cast<int>(_selected.size()); }

    // Selection edits. Every setter emits selectionChanged() exactly when the
    // selection actually changed.
    void setSelection(const pxr::SdfPathVector& paths);
    void addSelection(const pxr::SdfPathVector& paths);
    void removeSelection(const pxr::SdfPathVector& paths);
    void toggleSelection(const pxr::SdfPath& path);
    void clearSelection();

    // Viewport picking: `path` empty means the click hit nothing. With
    // `append` (Ctrl/Shift held) a hit adds to the selection and a miss
    // leaves it alone; without, the hit replaces the selection and a miss
    // clears it.
    void applyPick(const pxr::SdfPath& path, bool append);

Q_SIGNALS:
    void selectionChanged();

private:
    bool insertPath(const pxr::SdfPath& path);
    void erasePath(const pxr::SdfPath& path);

    pxr::UsdStageRefPtr _stage;
    pxr::SdfPathVector _selected;
    std::unordered_set<pxr::SdfPath, pxr::TfHash> _member;
};

#endif // USDSTUDIO_SELECTIONMANAGER_H
