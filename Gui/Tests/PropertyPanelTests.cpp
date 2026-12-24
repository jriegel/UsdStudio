// (c)2024 Juergen Riegel, mail@juergen-riegel.net
//
// The Properties dock's Qt-free data layer: section building (Transform ops
// in xformOpOrder order, Imageable, schema attributes, custom attributes,
// relationships), authored flags, enum token lists, and the text form of
// values - which must round-trip through UsdStudio::Cli::parseTypedValue so
// an editor commit always lands on the shared undo stack via attr.set.

#include <Cli/TypedValue.h>
#include <Properties/PrimProperties.h>

#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/schema.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/usd/relationship.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformOp.h"
#include "pxr/usd/usdGeom/xformable.h"

#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{

int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

const PrimProperties::Entry* findEntry(const std::vector<PrimProperties::Section>& sections,
                                       const std::string& name)
{
    for (const auto& s : sections)
        for (const auto& e : s.entries)
            if (e.name == name)
                return &e;
    return nullptr;
}

const PrimProperties::Section* findSection(
    const std::vector<PrimProperties::Section>& sections, const std::string& title)
{
    for (const auto& s : sections)
        if (s.title == title)
            return &s;
    return nullptr;
}

// formatValue -> parseTypedValue must yield the identical value back.
template <class T>
void roundTrip(const std::string& typeName, const T& value)
{
    const VtValue v(value);
    const std::string text = PrimProperties::formatValue(v, SdfSchema::GetInstance().FindType(typeName));
    bool ok = false;
    try
    {
        ok = (UsdStudio::Cli::parseTypedValue(typeName, text) == v);
    }
    catch (const std::exception& e)
    {
        std::cout << "note  " << typeName << " parse failed: " << e.what()
                  << " (text '" << text << "')" << std::endl;
    }
    check(ok, "round-trip " + typeName + " -> '" + text + "'");
}

} // namespace

int main()
{
    // ---- value text form --------------------------------------------------
    roundTrip<bool>("bool", true);
    roundTrip<int>("int", -42);
    roundTrip<std::int64_t>("int64", 123456789);
    roundTrip<float>("float", 0.1f);
    roundTrip<double>("double", 3.5);
    roundTrip<GfHalf>("half", GfHalf(1.5f));
    roundTrip<TfToken>("token", TfToken("My_Purpose"));
    roundTrip<std::string>("string", std::string("hello, world"));
    roundTrip<std::string>("string", std::string(""));
    roundTrip<GfVec3f>("point3f", GfVec3f(-0.5f, 2.0f, 1e20f));
    roundTrip<GfVec3d>("point3d", GfVec3d(1, 2, 3));
    roundTrip<GfVec4f>("color4f", GfVec4f(0.1f, 0.2f, 0.3f, 1));
    roundTrip<GfQuatf>("quatf", GfQuatf(0.707f, 0.707f, 0, 0));
    roundTrip<GfMatrix4d>("matrix4d", GfMatrix4d(2).SetTranslate(GfVec3d(1, 2, 3)));
    roundTrip<VtFloatArray>("float[]", VtFloatArray{1, 2.5f, -3});
    roundTrip<VtTokenArray>("token[]", VtTokenArray{TfToken("a"), TfToken("xformOp:translate")});
    roundTrip<VtStringArray>("string[]", VtStringArray{"a, b", "plain"});
    roundTrip<VtVec3fArray>("point3f[]",
        VtVec3fArray{GfVec3f(-0.5f, -0.5f, 0), GfVec3f(0.5f, 0.5f, 1)});
    roundTrip<VtVec3fArray>("normal3f[]", VtVec3fArray{GfVec3f(0, 0, 1)});

    check(UsdStudio::Cli::isSupportedValueType("point3f"), "point3f is editable type");
    check(UsdStudio::Cli::isSupportedValueType("float4[]"), "float4[] is editable type");
    check(!UsdStudio::Cli::isSupportedValueType("uniform token"),
          "uniform token is not editable type");
    check(!UsdStudio::Cli::isSupportedValueType(""), "empty type is not editable");

    // ---- section building --------------------------------------------------
    UsdStageRefPtr stage = UsdStage::CreateInMemory();

    UsdGeomMesh mesh(stage->DefinePrim(SdfPath("/Box"), TfToken("Mesh")));
    // Out-of-alphabet op order on purpose: the dock must show them in
    // xformOpOrder sequence, not definition order.
    UsdGeomXformable xformable(mesh.GetPrim());
    UsdGeomXformOp translateOp = xformable.AddXformOp(UsdGeomXformOp::TypeTranslate);
    UsdGeomXformOp scaleOp = xformable.AddXformOp(UsdGeomXformOp::TypeScale);
    translateOp.Set(GfVec3d(1, 2, 3));
    scaleOp.Set(GfVec3d(2, 2, 2));
    xformable.SetXformOpOrder({ translateOp, scaleOp });
    mesh.CreatePurposeAttr().Set(UsdGeomTokens->proxy);
    mesh.CreatePointsAttr(VtValue(VtVec3fArray{
        GfVec3f(-0.5f, -0.5f, -0.5f), GfVec3f(0.5f, -0.5f, -0.5f),
        GfVec3f(0.5f, 0.5f, -0.5f), GfVec3f(-0.5f, 0.5f, -0.5f) }));

    UsdAttribute custom = mesh.GetPrim().CreateAttribute(TfToken("custom:myIntensity"),
                                                         SdfValueTypeNames->Float);
    custom.Set(3.5f);

    UsdRelationship rel = mesh.GetPrim().CreateRelationship(TfToken("my:customRel"));
    rel.SetTargets({ SdfPath("/Whatever") });

    const auto sections = PrimProperties::buildSections(mesh.GetPrim());

    auto sectionOf = [&](const std::string& t) { return findSection(sections, t); };
    check(sectionOf("Transform") != nullptr, "Transform section present");
    check(sectionOf("Imageable") != nullptr, "Imageable section present");
    check(sectionOf("Attributes (Mesh)") != nullptr, "Attributes (Mesh) section present");
    check(sectionOf("Custom Attributes") != nullptr, "Custom Attributes section present");
    check(sectionOf("Relationships") != nullptr, "Relationships section present");

    if (const auto* tf = sectionOf("Transform"))
    {
        check(tf->entries.size() == 3 &&
                  tf->entries[0].name == "xformOp:translate" &&
                  tf->entries[1].name == "xformOp:scale" &&
                  tf->entries[2].name == "xformOpOrder",
              "ops follow xformOpOrder with the order row last");
        check(!tf->entries.empty() && tf->entries[0].displayName == "translate",
              "xformOp: prefix stripped from display name");
    }

    const auto* translate = findEntry(sections, "xformOp:translate");
    check(translate && translate->valueText == "(1, 2, 3)" && translate->editable &&
              translate->authored,
          "translate shows (1, 2, 3), authored and editable");

    const auto* order = findEntry(sections, "xformOpOrder");
    check(order && !order->editable, "xformOpOrder row is read-only");

    const auto* purpose = findEntry(sections, "purpose");
    check(purpose && purpose->valueText == "proxy" && purpose->authored &&
              purpose->allowedTokens.size() == 4,
          "purpose combo with authored value proxy");

    const auto* visibility = findEntry(sections, "visibility");
    check(visibility && visibility->valueText == "inherited" && !visibility->authored &&
              visibility->allowedTokens.size() == 3,
          "unauthored visibility shows the inherited default");

    const auto* points = findEntry(sections, "points");
    check(points && points->authored && points->typeName == "point3f[]",
          "mesh points row authored, typed point3f[]");
    if (points)
    {
        // The formatted points must be parseable back (attr.set commit).
        try
        {
            const VtValue back = UsdStudio::Cli::parseTypedValue("point3f[]", points->valueText);
            check(back.Get<VtVec3fArray>().size() == 4, "mesh points text parses back");
        }
        catch (const std::exception& e)
        {
            std::cout << "note  points parse: " << e.what() << std::endl;
            check(false, "mesh points text parses back");
        }
    }

    const auto* myIntensity = findEntry(sections, "custom:myIntensity");
    check(myIntensity && myIntensity->valueText == "3.5" && myIntensity->authored &&
              myIntensity->editable,
          "custom:myIntensity float row editable");

    const auto* customRel = findEntry(sections, "my:customRel");
    check(customRel && customRel->relationship && !customRel->editable &&
              customRel->valueText == "/Whatever",
          "relationship row read-only with target list");

    // USD 26.11 models Gprim appearance as schema primvars: displayColor is
    // authored per-instance as primvars:displayColor (color3f[]). It must
    // show even when unauthored, with the schema type.
    const auto* displayColor = findEntry(sections, "primvars:displayColor");
    check(displayColor && displayColor->typeName == "color3f[]" &&
              !displayColor->authored && displayColor->editable,
          "schema primvars:displayColor row present and editable");

    // A huge authored array must degrade to read-only (no 2 MB line edit).
    UsdGeomMesh big(stage->DefinePrim(SdfPath("/Big"), TfToken("Mesh")));
    VtVec3fArray many(5000, GfVec3f(0.123456789f, 0.123456789f, 0.123456789f));
    big.CreatePointsAttr(VtValue(many));
    const auto bigSections = PrimProperties::buildSections(big.GetPrim());
    const auto* bigPoints = findEntry(bigSections, "points");
    check(bigPoints && !bigPoints->editable && bigPoints->valueText.size() > 4000,
          "oversized array row falls back to read-only");

    std::cout << (failures ? "FAILURES: " : "ALL PASSED")
              << (failures ? std::to_string(failures) : "") << std::endl;
    return failures ? 1 : 0;
}
