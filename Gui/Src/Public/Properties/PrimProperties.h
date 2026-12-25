// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/valueTypeName.h"
#include "pxr/usd/usd/prim.h"

#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

// Qt-free data layer behind the Properties dock: turns one UsdPrim into a
// list of collapsible sections (Transform / Imageable / schema attributes /
// custom attributes / relationships) whose entries carry everything the
// editor widgets need: the value rendered as text that
// UsdStudio::Cli::parseTypedValue accepts (so an edit is committed through
// the registered "attr.set" command and lands on the shared undo stack), the
// authored/inherited state, and the token list for enum-like attributes
// (purpose, visibility).
//
// Nothing here outlives the call: the dock rebuilds after every
// ObjectsChanged, exactly like UsdStageModel drops its nodes, so no USD
// object is ever cached.
namespace PrimProperties
{

// One row of the dock.
struct Entry
{
    std::string name;             // USD attribute/relationship name
    std::string displayName;      // shown in the dock ("xformOp:" stripped)
    std::string typeName;         // SdfValueTypeName name ("" when unknown)
    std::string valueText;        // composed value, parseable when editable
    std::string defaultText;      // schema default shown when not authored
    std::vector<std::string> allowedTokens; // combo values when non-empty
    bool editable = false;        // false: rels, unsupported, arrays or huge values
    bool authored = false;        // locally authored (vs default/inherited)
    bool relationship = false;    // row is a relationship target list
    bool array = false;           // array-valued: valueText is NOT built
    std::size_t arrayCount = 0;   // element count when 'array' (0: no value)
};

struct Section
{
    std::string title;            // "Transform", "Imageable", ...
    std::vector<Entry> entries;
};

// Builds the dock's content for one prim; invalid prims yield no sections.
// Order: Transform (when the prim carries xform ops), Imageable (purpose,
// visibility, ...), "Attributes (<typeName>)" for everything the applied
// schemas contribute, Custom Attributes, Relationships.
std::vector<Section> buildSections(const UsdPrim& prim);

// Renders 'value' in the exact text form parseTypedValue accepts for 'type'
// ("true", "(1, 2, 3)", "1, 2, 3", quoted strings, ...). Returns "" for
// value types the CLI text format does not cover.
std::string formatValue(const VtValue& value, const SdfValueTypeName& type);

} // namespace PrimProperties
