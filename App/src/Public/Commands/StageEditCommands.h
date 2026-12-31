// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include "ICommand.h"

#include "pxr/base/gf/vec3d.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/valueTypeName.h"

#include <array>
#include <string>
#include <string_view>

class Document;

// Defines (or activates) a prim. Registration is "prim.define <path> [typeName]".
//
// Undo removes a prim that this command created. If the prim already existed
// as an "over", undo restores its previous activity instead of deleting it.
// The command stores the path, never a UsdPrim (see ICommand.h).
//
// Note on SdfChangeBlock: wrapping a *single* DefinePrim in one makes this
// prebuilt OpenUSD 26.11 report "Failed to define UsdPrim" (see AGENTS.md),
// so the command intentionally runs without a change block.
class PrimDefineCommand : public ICommand
{
public:
    PrimDefineCommand(Document& document, std::string pathText, std::string typeName);

    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 2> argNames() { return { "path", "typeName" }; };

private:
    Document& document_;
    pxr::SdfPath path_;
    std::string typeName_;

    // Undo state.
    bool createdPrim_ = false;
    bool restoredActivity_ = false;
    bool previousActive_ = true;
};

// Sets an attribute value. Registration is
// "attr.set <primPath> <attrName> <valueText> [typeName]"; the value text is
// converted with Cli::parseTypedValue, which reports unknown types or
// malformed literals as CommandError::InvalidValue.
//
// Undo restores the previously authored value (or clears the attribute when
// it had none). Attributes created by this command are removed again.
class AttrSetCommand : public ICommand
{
public:
    AttrSetCommand(Document& document, std::string primPathText, std::string attrNameText,
        std::string valueText, std::string typeName);

    // Throws CommandError for a missing prim/attribute or a bad literal.
    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 4> argNames()
    {
        return { "primPath", "attrName", "valueText", "typeName" };
    };

private:
    Document& document_;
    pxr::SdfPath primPath_;
    pxr::TfToken attrName_;
    std::string valueText_;
    std::string typeName_;

    bool createdAttribute_ = false;
    bool hadPreviousValue_ = false;
    pxr::VtValue previousValue_;
};

// Removes a locally authored attribute value. Registration is
// "attr.clear <primPath> <attrName>".
//
// For a schema attribute this leaves the attribute in place with no authored
// value (the prim falls back to the schema default); for an attribute no
// schema contributes (custom ones), the attribute is removed outright, which
// is what unchecking an entry in the Properties dock means. Undo restores the
// exact previous value (re-creating a removed attribute with its old type).
class AttrClearCommand : public ICommand
{
public:
    AttrClearCommand(Document& document, std::string primPathText, std::string attrNameText);

    // Throws CommandError when the prim/attribute is missing or the attribute
    // has no locally authored value.
    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 2> argNames()
    {
        return { "primPath", "attrName" };
    };

private:
    Document& document_;
    pxr::SdfPath primPath_;
    pxr::TfToken attrName_;

    // Undo state, captured during execute().
    bool hadValue_ = false;
    bool removedAttribute_ = false;
    pxr::SdfValueTypeName previousType_;
    pxr::VtValue previousValue_;
};

// Adds a file reference to a prim. Registration is
// "reference.add <primPath> <assetPath>".
//
// The file name is stored as given (relative identifiers resolve against the
// prim's root layer); Windows backslashes are normalized to '/'. Fails as a
// precondition when the prim already references the same file. Undo removes
// exactly the reference this command added.
class ReferenceAddCommand : public ICommand
{
public:
    ReferenceAddCommand(Document& document, std::string primPathText, std::string assetPathText);

    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 2> argNames()
    {
        return { "primPath", "assetPath" };
    };

private:
    Document& document_;
    pxr::SdfPath primPath_;
    std::string assetPath_;

    bool added_ = false;
};

// Adds a payload to a prim. Registration is
// "payload.add <primPath> <assetPath>". The payload file must declare a
// default prim (that subtree is what loads under the prim). Same identifier
// normalization and undo semantics as ReferenceAddCommand.
class PayloadAddCommand : public ICommand
{
public:
    PayloadAddCommand(Document& document, std::string primPathText, std::string assetPathText);

    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 2> argNames()
    {
        return { "primPath", "assetPath" };
    };

private:
    Document& document_;
    pxr::SdfPath primPath_;
    std::string assetPath_;

    bool added_ = false;
};

// Adds a transform op to a prim and appends it to xformOpOrder. Registration
// is "xform.add <primPath> <opType> [opSuffix]". The prim's schema must
// inherit Xformable (for example "Xform").
//
// opType is one of the UsdGeom op names (translate, rotateX/Y/Z, the six
// rotate*XYZ permutations, rotateOrientation, orient, scale, transform); the
// attribute is created with its correct type and an identity value so the
// stage stays renderable. A plain translate is authored as a double3 through
// UsdGeomXformable::AddTranslateOp() so PrimTranslateCommand can read it back
// as GfVec3d. An optional opSuffix stacks a second op of the same kind
// ("xformOp:translate:suffix"). Undo removes the attribute and restores the
// previous xformOpOrder.
class XformAddCommand : public ICommand
{
public:
    XformAddCommand(Document& document, std::string primPathText, std::string opType,
        std::string opSuffix);

    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 3> argNames()
    {
        return { "primPath", "opType", "opSuffix" };
    };

private:
    Document& document_;
    pxr::SdfPath primPath_;
    std::string opType_;
    std::string opSuffix_;
    pxr::TfToken attrName_;

    // Undo state.
    bool createdOpAttr_ = false;
    bool hadPreviousOrder_ = false;
    pxr::VtTokenArray previousOrder_;
};

// Sets an absolute translate op on a prim. Registration is
// "prim.translate <path> <x> <y> <z>".
//
// The prim's plain "xformOp:translate" op is reused when it already sits in
// xformOpOrder; otherwise one is added. Undo restores the previous value, and
// for an op this command added it also restores the previous xformOpOrder and
// removes the attribute again, so the prim ends up exactly as it was.
//
// Like the other stage edits this stores the path rather than a UsdPrim, and it
// runs without an SdfChangeBlock (see PrimDefineCommand above).
class PrimTranslateCommand : public ICommand
{
public:
    PrimTranslateCommand(Document& document, std::string pathText, pxr::GfVec3d translate);

    // Throws CommandError for a missing stage/prim or a relative path.
    void execute() override;
    void undo() override;
    std::string description() const override;

    static constexpr std::array<std::string_view, 4> argNames()
    {
        return { "path", "x", "y", "z" };
    };

private:
    Document& document_;
    pxr::SdfPath path_;
    pxr::GfVec3d value_;

    // Undo state.
    bool createdOp_ = false;
    bool hadPreviousValue_ = false;
    pxr::GfVec3d previousValue_;
    bool hadPreviousOrder_ = false;
    pxr::VtTokenArray previousOrder_;
};

