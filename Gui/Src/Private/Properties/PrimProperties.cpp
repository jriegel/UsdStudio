// (c)2024 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Properties/PrimProperties.h"

#include <Cli/TypedValue.h>

#include "pxr/base/gf/half.h"
#include "pxr/base/gf/matrix2d.h"
#include "pxr/base/gf/matrix3d.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/quatd.h"
#include "pxr/base/gf/quatf.h"
#include "pxr/base/gf/quath.h"
#include "pxr/base/gf/timeCode.h"
#include "pxr/base/gf/vec2d.h"
#include "pxr/base/gf/vec2f.h"
#include "pxr/base/gf/vec2h.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/gf/vec3h.h"
#include "pxr/base/gf/vec4d.h"
#include "pxr/base/gf/vec4f.h"
#include "pxr/base/gf/vec4h.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/assetPath.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/valueTypeName.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primDefinition.h"
#include "pxr/usd/usd/relationship.h"
#include "pxr/usd/usd/timeCode.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdGeom/xformOp.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace PrimProperties
{

namespace
{

// Text form the CLI parser reads back with the same precision it writes
// (%.9g keeps every float exact and stays compact for doubles).
std::string numStr(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return buf;
}

template <class V>
std::string tupleStr(const V& v)
{
    std::string out = "(";
    for (size_t i = 0; i < V::dimension; ++i)
    {
        if (i)
            out += ", ";
        out += numStr(static_cast<double>(v[i]));
    }
    out += ")";
    return out;
}

template <class Q>
std::string quatStr(const Q& q)
{
    return "(" + numStr(static_cast<double>(q.GetReal())) + ", " +
           numStr(static_cast<double>(q.GetImaginary()[0])) + ", " +
           numStr(static_cast<double>(q.GetImaginary()[1])) + ", " +
           numStr(static_cast<double>(q.GetImaginary()[2])) + ")";
}

template <class M>
std::string matrixStr(const M& m)
{
    // GetArray() is row-major, matching the parser's flattening order.
    const double* data = m.GetArray();
    std::string out = "(";
    for (size_t r = 0; r < M::numRows; ++r)
    {
        if (r)
            out += ", ";
        out += "(";
        for (size_t c = 0; c < M::numColumns; ++c)
        {
            if (c)
                out += ", ";
            out += numStr(data[r * M::numColumns + c]);
        }
        out += ")";
    }
    out += ")";
    return out;
}

// Scalar element text (strings quoted so commas/spaces survive the splitter).
std::string elemStr(const TfToken& t) { return t.GetString(); }
std::string elemStr(const std::string& s) { return "\"" + s + "\""; }
std::string elemStr(const SdfAssetPath& p) { return p.GetAssetPath(); }
// Constrained on the vector traits so the generic fallback does not swallow
// scalar array elements (long, unsigned long, ...), which have no dimension.
template <class V>
    requires requires { V::dimension; }
std::string elemStr(const V& v) { return tupleStr(v); }
std::string elemStr(bool b) { return b ? "true" : "false"; }
std::string elemStr(char v) { return numStr(static_cast<double>(v)); }
std::string elemStr(unsigned char v) { return numStr(v); }
std::string elemStr(short v) { return numStr(v); }
std::string elemStr(unsigned short v) { return numStr(v); }
std::string elemStr(int v) { return numStr(v); }
std::string elemStr(unsigned int v) { return numStr(v); }
std::string elemStr(long v) { return numStr(static_cast<double>(v)); }
std::string elemStr(unsigned long v) { return numStr(static_cast<double>(v)); }
std::string elemStr(long long v) { return numStr(static_cast<double>(v)); }
std::string elemStr(unsigned long long v) { return numStr(static_cast<double>(v)); }
std::string elemStr(float v) { return numStr(v); }
std::string elemStr(double v) { return numStr(v); }
std::string elemStr(GfHalf v) { return numStr(static_cast<float>(v)); }
std::string elemStr(const GfQuatf& q) { return quatStr(q); }
std::string elemStr(const GfQuatd& q) { return quatStr(q); }
std::string elemStr(const GfQuath& q) { return quatStr(q); }
std::string elemStr(const GfMatrix2d& m) { return matrixStr(m); }
std::string elemStr(const GfMatrix3d& m) { return matrixStr(m); }
std::string elemStr(const GfMatrix4d& m) { return matrixStr(m); }
std::string elemStr(const GfTimeCode& t) { return numStr(static_cast<double>(t)); }

template <class T>
std::string arrayStr(const VtArray<T>& a)
{
    std::string out;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (i)
            out += ", ";
        out += elemStr(a[i]);
    }
    return out;
}

// One VtValue -> text, or "" when the held type is not covered.
std::string heldValueStr(const VtValue& v)
{
#define USDSTUDIO_FMT(TYPE, EXPR)                       \
    if (v.IsHolding<TYPE>())                            \
        return EXPR;
#define USDSTUDIO_FMT_HOLD(TYPE)                        \
    if (v.IsHolding<TYPE>())                            \
        return elemStr(v.Get<TYPE>());
#define USDSTUDIO_FMT_ARRAY(TYPE)                       \
    if (v.IsHolding<TYPE>())                            \
        return arrayStr(v.Get<TYPE>());

    USDSTUDIO_FMT(bool, v.Get<bool>() ? "true" : "false")
    USDSTUDIO_FMT_HOLD(char)
    USDSTUDIO_FMT_HOLD(unsigned char)
    USDSTUDIO_FMT_HOLD(short)
    USDSTUDIO_FMT_HOLD(unsigned short)
    USDSTUDIO_FMT_HOLD(int)
    USDSTUDIO_FMT_HOLD(unsigned int)
    // std::int64_t/uint64_t, not long long: on Linux x86_64 int64_t is
    // `long`, and VtValue::IsHolding matches on type_info (long long is a
    // different type there), so a `long long` probe would miss and format
    // as "".
    USDSTUDIO_FMT_HOLD(std::int64_t)
    USDSTUDIO_FMT_HOLD(std::uint64_t)
    USDSTUDIO_FMT_HOLD(float)
    USDSTUDIO_FMT_HOLD(double)
    USDSTUDIO_FMT_HOLD(GfHalf)
    USDSTUDIO_FMT(TfToken, v.Get<TfToken>().GetString())
    USDSTUDIO_FMT(std::string, "\"" + v.Get<std::string>() + "\"")
    USDSTUDIO_FMT(SdfAssetPath, v.Get<SdfAssetPath>().GetAssetPath())
    USDSTUDIO_FMT(GfTimeCode, numStr(static_cast<double>(v.Get<GfTimeCode>())))

    USDSTUDIO_FMT_HOLD(GfVec2f) USDSTUDIO_FMT_HOLD(GfVec2d) USDSTUDIO_FMT_HOLD(GfVec2h)
    USDSTUDIO_FMT_HOLD(GfVec3f) USDSTUDIO_FMT_HOLD(GfVec3d) USDSTUDIO_FMT_HOLD(GfVec3h)
    USDSTUDIO_FMT_HOLD(GfVec4f) USDSTUDIO_FMT_HOLD(GfVec4d) USDSTUDIO_FMT_HOLD(GfVec4h)
    USDSTUDIO_FMT_HOLD(GfQuatf) USDSTUDIO_FMT_HOLD(GfQuatd) USDSTUDIO_FMT_HOLD(GfQuath)
    USDSTUDIO_FMT_HOLD(GfMatrix2d) USDSTUDIO_FMT_HOLD(GfMatrix3d) USDSTUDIO_FMT_HOLD(GfMatrix4d)

    USDSTUDIO_FMT_ARRAY(VtBoolArray)
    USDSTUDIO_FMT_ARRAY(VtCharArray)
    USDSTUDIO_FMT_ARRAY(VtUCharArray)
    USDSTUDIO_FMT_ARRAY(VtShortArray)
    USDSTUDIO_FMT_ARRAY(VtUShortArray)
    USDSTUDIO_FMT_ARRAY(VtIntArray)
    USDSTUDIO_FMT_ARRAY(VtUIntArray)
    USDSTUDIO_FMT_ARRAY(VtInt64Array)
    USDSTUDIO_FMT_ARRAY(VtUInt64Array)
    USDSTUDIO_FMT_ARRAY(VtHalfArray)
    USDSTUDIO_FMT_ARRAY(VtFloatArray)
    USDSTUDIO_FMT_ARRAY(VtDoubleArray)
    USDSTUDIO_FMT_ARRAY(VtStringArray)
    USDSTUDIO_FMT_ARRAY(VtTokenArray)
    USDSTUDIO_FMT_ARRAY(VtVec2fArray) USDSTUDIO_FMT_ARRAY(VtVec2dArray) USDSTUDIO_FMT_ARRAY(VtVec2hArray)
    USDSTUDIO_FMT_ARRAY(VtVec3fArray) USDSTUDIO_FMT_ARRAY(VtVec3dArray) USDSTUDIO_FMT_ARRAY(VtVec3hArray)
    USDSTUDIO_FMT_ARRAY(VtVec4fArray) USDSTUDIO_FMT_ARRAY(VtVec4dArray) USDSTUDIO_FMT_ARRAY(VtVec4hArray)
    USDSTUDIO_FMT_ARRAY(VtArray<GfQuatf>) USDSTUDIO_FMT_ARRAY(VtArray<GfQuatd>)
    USDSTUDIO_FMT_ARRAY(VtArray<GfMatrix2d>) USDSTUDIO_FMT_ARRAY(VtArray<GfMatrix3d>)
    USDSTUDIO_FMT_ARRAY(VtArray<GfMatrix4d>)
#undef USDSTUDIO_FMT
#undef USDSTUDIO_FMT_HOLD
#undef USDSTUDIO_FMT_ARRAY
    return std::string();
}

// Rows with more text than this would lock the line edit up; shown read-only.
constexpr size_t kEditableTextBudget = 4000;

// Element count of the held VtArray without formatting its contents - mesh
// arrays can carry hundreds of thousands of elements, and building one huge
// string per row is exactly what the dock must never do.
bool heldArraySize(const VtValue& v, size_t& count)
{
#define USDSTUDIO_SIZE(TYPE)                 \
    if (v.IsHolding<TYPE>()) {               \
        count = v.Get<TYPE>().size();        \
        return true;                         \
    }

    USDSTUDIO_SIZE(VtBoolArray)
    USDSTUDIO_SIZE(VtCharArray)
    USDSTUDIO_SIZE(VtUCharArray)
    USDSTUDIO_SIZE(VtShortArray)
    USDSTUDIO_SIZE(VtUShortArray)
    USDSTUDIO_SIZE(VtIntArray)
    USDSTUDIO_SIZE(VtUIntArray)
    USDSTUDIO_SIZE(VtInt64Array)
    USDSTUDIO_SIZE(VtUInt64Array)
    USDSTUDIO_SIZE(VtHalfArray)
    USDSTUDIO_SIZE(VtFloatArray)
    USDSTUDIO_SIZE(VtDoubleArray)
    USDSTUDIO_SIZE(VtStringArray)
    USDSTUDIO_SIZE(VtTokenArray)
    USDSTUDIO_SIZE(VtVec2fArray) USDSTUDIO_SIZE(VtVec2dArray) USDSTUDIO_SIZE(VtVec2hArray)
    USDSTUDIO_SIZE(VtVec3fArray) USDSTUDIO_SIZE(VtVec3dArray) USDSTUDIO_SIZE(VtVec3hArray)
    USDSTUDIO_SIZE(VtVec4fArray) USDSTUDIO_SIZE(VtVec4dArray) USDSTUDIO_SIZE(VtVec4hArray)
    USDSTUDIO_SIZE(VtArray<GfQuatf>) USDSTUDIO_SIZE(VtArray<GfQuatd>)
    USDSTUDIO_SIZE(VtArray<GfMatrix2d>) USDSTUDIO_SIZE(VtArray<GfMatrix3d>)
    USDSTUDIO_SIZE(VtArray<GfMatrix4d>)
#undef USDSTUDIO_SIZE
    return false;
}

Entry makeEntry(const UsdPrim& prim, const std::string& name,
                const UsdPrimDefinition& primDef)
{
    Entry e;
    e.name = name;
    e.displayName = (name.compare(0, 8, "xformOp:") == 0) ? name.substr(8) : name;

    const TfToken attrName(name);
    const UsdAttribute attr = prim.GetAttribute(attrName);

    // A schema attribute need not be authored on this prim; the prim
    // definition still knows its type and schema default, so the row stays
    // editable (attr.set authors it on demand).
    const UsdPrimDefinition::Attribute defAttr = primDef.GetAttributeDefinition(attrName);

    SdfValueTypeName type;
    if (attr)
        type = attr.GetTypeName();
    if (!type && defAttr)
        type = defAttr.GetTypeName();
    if (type)
        e.typeName = type.GetAsToken().GetString();

    VtValue value;
    if (attr)
    {
        e.authored = attr.HasAuthoredValue();
        attr.Get(&value, UsdTimeCode::Default()); // composed (incl. defaults)
    }
    if (value.IsEmpty() && defAttr)
    {
        defAttr.GetFallbackValue(&value); // schema default, e.g. visibility
    }

    // Array-valued attributes (points, indices, norms, ...) are shown as a
    // plain element count: editing them in a line edit makes no sense and
    // stringifying them is needlessly expensive for big meshes.
    if (type && type.IsArray())
    {
        e.array = true;
        heldArraySize(value, e.arrayCount);
    }
    else
    {
        e.valueText = heldValueStr(value);
        if (!e.authored && !value.IsEmpty())
            e.defaultText = e.valueText;
    }

    // xformOpOrder stays read-only: reordering ops must keep the op
    // attributes consistent, which a plain attr.set cannot guarantee.
    e.editable = !e.array && UsdStudio::Cli::isSupportedValueType(e.typeName) &&
                 name != "xformOpOrder" && e.valueText.size() <= kEditableTextBudget;

    if (name == "purpose")
        e.allowedTokens = { "default", "render", "proxy", "preview" };
    else if (name == "visibility")
        e.allowedTokens = { "inherited", "invisible", "invisibleImageable" };

    return e;
}

} // namespace

std::string formatValue(const VtValue& value, const SdfValueTypeName& type)
{
    (void)type; // the held C++ type fully determines the text form
    if (value.IsEmpty())
        return std::string();
    return heldValueStr(value);
}

std::vector<Section> buildSections(const UsdPrim& prim)
{
    std::vector<Section> sections;
    if (!prim || !prim.IsValid())
        return sections;

    // Schema attributes (authored or not) first, then locally authored custom
    // attributes that no schema declares.
    const UsdPrimDefinition& primDef = prim.GetPrimDefinition();
    std::vector<std::string> names;
    for (const TfToken& propName : primDef.GetPropertyNames())
    {
        if (primDef.GetAttributeDefinition(propName))
            names.push_back(propName.GetString());
    }
    for (const UsdAttribute& attr : prim.GetAttributes())
    {
        const std::string n = attr.GetName().GetString();
        if (std::find(names.begin(), names.end(), n) == names.end())
            names.push_back(n);
    }

    const TfTokenVector imageableNames =
        UsdGeomImageable::GetSchemaAttributeNames(/*includeInherited=*/false);

    std::vector<Entry> transform;
    std::vector<Entry> imageable;
    std::vector<Entry> schemaAttrs;
    std::vector<Entry> custom;
    Entry orderEntry;
    bool hasOrder = false;

    for (const std::string& n : names)
    {
        if (n.compare(0, 7, "xformOp") == 0)
        {
            if (n == "xformOpOrder")
            {
                orderEntry = makeEntry(prim, n, primDef);
                hasOrder = true;
            }
            else
            {
                transform.push_back(makeEntry(prim, n, primDef));
            }
        }
        else if (std::find(imageableNames.begin(), imageableNames.end(), TfToken(n)) !=
                 imageableNames.end())
        {
            imageable.push_back(makeEntry(prim, n, primDef));
        }
        else if (const UsdAttribute attr = prim.GetAttribute(TfToken(n));
                 attr && attr.IsCustom())
        {
            custom.push_back(makeEntry(prim, n, primDef));
        }
        else
        {
            schemaAttrs.push_back(makeEntry(prim, n, primDef));
        }
    }

    // Show the ops in the order the renderer applies them.
    if (!transform.empty())
    {
        bool resetsXformStack = false;
        const std::vector<UsdGeomXformOp> orderedOps =
            UsdGeomXformable(prim).GetOrderedXformOps(&resetsXformStack);
        if (!resetsXformStack && !orderedOps.empty())
        {
            std::vector<Entry> sorted;
            sorted.reserve(transform.size());
            for (const UsdGeomXformOp& op : orderedOps)
            {
                const std::string opName = op.GetName().GetString();
                const auto it = std::find_if(transform.begin(), transform.end(),
                    [&](const Entry& e) { return e.name == opName; });
                if (it != transform.end())
                {
                    sorted.push_back(*it);
                    transform.erase(it);
                }
            }
            for (Entry& e : transform) // ops not in the order list
                sorted.push_back(std::move(e));
            transform = std::move(sorted);
        }
    }

    if (!transform.empty() || hasOrder)
    {
        Section s{ "Transform", std::move(transform) };
        if (hasOrder)
            s.entries.push_back(std::move(orderEntry));
        if (!s.entries.empty())
            sections.push_back(std::move(s));
    }
    if (!imageable.empty())
        sections.push_back({ "Imageable", std::move(imageable) });
    if (!schemaAttrs.empty())
        sections.push_back({ "Attributes (" + prim.GetTypeName().GetString() + ")",
                             std::move(schemaAttrs) });
    if (!custom.empty())
        sections.push_back({ "Custom Attributes", std::move(custom) });

    // Relationships: targets are displayed; editing them needs a dedicated
    // command (attr.set only covers attributes), so these rows are read-only.
    std::vector<Entry> rels;
    for (const UsdRelationship& rel : prim.GetRelationships())
    {
        Entry e;
        e.name = rel.GetName().GetString();
        e.displayName = e.name;
        e.relationship = true;
        SdfPathVector targets;
        rel.GetTargets(&targets);
        for (size_t i = 0; i < targets.size(); ++i)
        {
            if (i)
                e.valueText += ", ";
            e.valueText += targets[i].GetAsString();
        }
        e.authored = rel.HasAuthoredTargets();
        rels.push_back(std::move(e));
    }
    if (!rels.empty())
        sections.push_back({ "Relationships", std::move(rels) });

    return sections;
}

} // namespace PrimProperties
