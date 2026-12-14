#include "../../Public/Selection/SelectionManager.h"

#include "pxr/usd/usd/prim.h"

SelectionManager::SelectionManager(QObject* parent)
    : QObject(parent)
{
}

void SelectionManager::setStage(const pxr::UsdStageRefPtr& stage)
{
    _stage = stage;

    // Drop prims the new stage does not have (open/close document, or prims
    // removed by an undo step). No stage at all (document closed) invalidates
    // every path.
    bool changed = false;
    if (!_selected.empty()) {
        for (std::size_t i = 0; i < _selected.size();) {
            const pxr::UsdPrim prim =
                _stage ? _stage->GetPrimAtPath(_selected[i]) : pxr::UsdPrim();
            if (!prim || !prim.IsValid()) {
                erasePath(_selected[i]);
                changed = true;
            } else {
                ++i;
            }
        }
    }
    if (changed)
        Q_EMIT selectionChanged();
}

bool SelectionManager::isSelected(const pxr::SdfPath& path) const
{
    return _member.contains(path);
}

bool SelectionManager::insertPath(const pxr::SdfPath& path)
{
    if (path.IsEmpty() || !_member.insert(path).second)
        return false;
    _selected.push_back(path);
    return true;
}

void SelectionManager::erasePath(const pxr::SdfPath& path)
{
    if (_member.erase(path) == 0)
        return;
    for (auto it = _selected.begin(); it != _selected.end(); ++it) {
        if (*it == path) {
            _selected.erase(it);
            break;
        }
    }
}

void SelectionManager::setSelection(const pxr::SdfPathVector& paths)
{
    // _member is always exactly the set of _selected, so vector equality
    // (insertion order included) means nothing to do.
    if (_selected == paths)
        return;

    _selected.clear();
    _member.clear();
    for (const pxr::SdfPath& path : paths)
        insertPath(path);
    Q_EMIT selectionChanged();
}

void SelectionManager::addSelection(const pxr::SdfPathVector& paths)
{
    bool changed = false;
    for (const pxr::SdfPath& path : paths)
        changed = insertPath(path) || changed;
    if (changed)
        Q_EMIT selectionChanged();
}

void SelectionManager::removeSelection(const pxr::SdfPathVector& paths)
{
    if (paths.empty() || _selected.empty())
        return;
    const std::size_t before = _selected.size();
    for (const pxr::SdfPath& path : paths)
        erasePath(path);
    if (_selected.size() != before)
        Q_EMIT selectionChanged();
}

void SelectionManager::toggleSelection(const pxr::SdfPath& path)
{
    if (_member.contains(path))
        erasePath(path);
    else if (!insertPath(path))
        return;
    Q_EMIT selectionChanged();
}

void SelectionManager::clearSelection()
{
    if (_selected.empty())
        return;
    _selected.clear();
    _member.clear();
    Q_EMIT selectionChanged();
}

void SelectionManager::applyPick(const pxr::SdfPath& path, bool append)
{
    if (append) {
        if (!path.IsEmpty()) {
            // Ctrl/Shift + hit: a second click on an already selected prim
            // deselects it (the usual multi-select convention).
            if (isSelected(path))
                erasePath(path);
            else
                insertPath(path);
            Q_EMIT selectionChanged();
        }
        return;
    }

    if (path.IsEmpty()) {
        clearSelection();
        return;
    }
    if (_selected.size() == 1 && _selected.front() == path)
        return;
    setSelection(pxr::SdfPathVector{path});
}
