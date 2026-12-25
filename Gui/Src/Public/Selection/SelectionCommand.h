// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include "Commands/ICommand.h"

#include "pxr/usd/sdf/path.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE

class SelectionManager;

// Makes one SelectionManager change undoable: it stores the before/after
// selection and replays it through the manager. Pushed onto the shared
// CommandHistory by MainWindow whenever the user changes the selection, so
// Ctrl+Z walks back through selections just like through stage edits.
//
// 'applying' is a flag owned by MainWindow that gates its "push on
// selectionChanged" bridge: the guard below raises it while this command
// runs, so the signal the command itself triggers never pushes a second
// command - that also covers undos coming from the remote CLI, which replays
// the very same history.
class SelectionCommand : public ICommand
{
public:
    SelectionCommand(SelectionManager& manager, bool& applying,
                     SdfPathVector before, SdfPathVector after)
        : manager_(manager)
        , applying_(applying)
        , before_(std::move(before))
        , after_(std::move(after))
    {
    }

    void execute() override
    {
        Guard guard(applying_);
        manager_.setSelection(after_);
    }

    void undo() override
    {
        Guard guard(applying_);
        manager_.setSelection(before_);
    }

    std::string description() const override
    {
        if (after_.empty())
            return "Clear selection";
        std::string text = "Select";
        const size_t shown = std::min(after_.size(), size_t(3));
        for (size_t i = 0; i < shown; ++i)
            text += " " + after_[i].GetAsString();
        if (after_.size() > shown)
            text += " (+" + std::to_string(after_.size() - shown) + " more)";
        return text;
    }

private:
    struct Guard
    {
        explicit Guard(bool& flag) : flag_(flag) { flag_ = true; }
        ~Guard() { flag_ = false; }
        bool& flag_;
    };

    SelectionManager& manager_;
    bool& applying_;
    SdfPathVector before_;
    SdfPathVector after_;
};
