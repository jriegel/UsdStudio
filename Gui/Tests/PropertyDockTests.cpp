// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// Widget-level checks for the Properties dock (PropertyDock):
//   * the rebuild after setStage/setPrimPath produces the section headers
//     and editors PrimProperties describes (needs the singleShot coalescing
//     timer, so events are processed),
//   * commits leave the dock through the command request signals: unchecking
//     the authored box fires attrClearRequested, picking a purpose token
//     fires attrSetRequested with the bare token text,
//   * an empty selection falls back to the hint state.

#include <Properties/PropertyDock.h>

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/valueTypeName.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <iostream>
#include <string_view>
#include <vector>

namespace
{

using pxr::GfVec3f;
using pxr::SdfPath;
using pxr::TfToken;
using pxr::UsdGeomMesh;
using pxr::UsdStage;
using pxr::UsdStageRefPtr;
using pxr::VtVec3fArray;

int failures = 0;

void check(bool condition, std::string_view what)
{
    std::cout << (condition ? "PASS  " : "FAIL  ") << what << std::endl;
    if (!condition)
        ++failures;
}

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);

    UsdStageRefPtr stage = UsdStageRefPtr(UsdStage::CreateInMemory());
    UsdGeomMesh mesh(stage->DefinePrim(SdfPath("/Box"), TfToken("Mesh")));
    mesh.CreatePurposeAttr().Set(TfToken("proxy"));
    mesh.CreatePointsAttr(pxr::VtValue(VtVec3fArray{
        GfVec3f(-0.5f, -0.5f, -0.5f), GfVec3f(0.5f, -0.5f, -0.5f),
        GfVec3f(0.5f, 0.5f, -0.5f), GfVec3f(-0.5f, 0.5f, -0.5f) }));
    mesh.GetPrim().CreateAttribute(TfToken("custom:myIntensity"),
                                   pxr::SdfValueTypeNames->Float).Set(3.5f);

    PropertyDock dock;
    dock.setStage(stage);
    dock.setPrimPath(SdfPath("/Box"));
    // Rebuilds are coalesced onto the next event-loop turn.
    QCoreApplication::processEvents();

    // Section headers and the sticky header.
    const auto sectionHeads = dock.findChildren<QToolButton*>();
    bool sawImageable = false, sawAttributes = false, sawCustom = false;
    for (const QToolButton* b : sectionHeads)
    {
        const QString t = b->text();
        sawImageable = sawImageable || t == QStringLiteral("Imageable");
        sawAttributes = sawAttributes || t.startsWith(QStringLiteral("Attributes ("));
        sawCustom = sawCustom || t == QStringLiteral("Custom Attributes");
    }
    check(sawImageable && sawAttributes && sawCustom, "sections rebuilt from the prim");

    bool headerShowsPath = false;
    for (const QLabel* l : dock.findChildren<QLabel*>())
        headerShowsPath = headerShowsPath || l->text().contains(QStringLiteral("/Box"));
    check(headerShowsPath, "sticky header names the prim");

    // Signal capture: what MainWindow would run through attr.set/attr.clear.
    struct Commit { QString path, name, value, type; };
    std::vector<Commit> sets;
    std::vector<std::pair<QString, QString>> clears;
    QObject::connect(&dock, &PropertyDock::attrSetRequested,
                     [&sets](const QString& p, const QString& n, const QString& v, const QString& t) {
                         sets.push_back({ p, n, v, t });
                     });
    QObject::connect(&dock, &PropertyDock::attrClearRequested,
                     [&clears](const QString& p, const QString& n) { clears.push_back({ p, n }); });

    // The custom:myIntensity row holds exactly one checkbox: the authored
    // marker. Unchecking it must request attr.clear.
    QLabel* intensityLabel = nullptr;
    for (QLabel* l : dock.findChildren<QLabel*>())
        if (l->text() == QStringLiteral("custom:myIntensity"))
            intensityLabel = l;
    check(intensityLabel != nullptr, "custom float row shows with its attribute name");
    if (intensityLabel)
    {
        QCheckBox* authored = intensityLabel->parentWidget()->findChild<QCheckBox*>();
        check(authored && authored->isChecked(), "authored checkbox checked for authored value");
        if (authored)
            authored->setChecked(false);
        check(clears.size() == 1 && clears[0].first == QStringLiteral("/Box")
                  && clears[0].second == QStringLiteral("custom:myIntensity"),
              "unchecking the authored box requests attr.clear");
    }

    // The purpose combo commits bare token text through attrSetRequested.
    QComboBox* purposeCombo = nullptr;
    for (QLabel* l : dock.findChildren<QLabel*>())
        if (l->text() == QStringLiteral("purpose"))
            purposeCombo = l->parentWidget()->findChild<QComboBox*>();
    check(purposeCombo && purposeCombo->currentText() == QStringLiteral("proxy"),
          "purpose combo shows the authored token");
    if (purposeCombo)
    {
        purposeCombo->setCurrentText(QStringLiteral("default"));
        check(sets.size() == 1 && sets[0].name == QStringLiteral("purpose")
                  && sets[0].value == QStringLiteral("default")
                  && sets[0].type == QStringLiteral("token"),
              "combo choice requests attr.set with the bare token");
    }

    // Empty selection -> hint state, no section buttons.
    dock.setPrimPath(SdfPath());
    QCoreApplication::processEvents();
    const auto headsAfter = dock.findChildren<QToolButton*>();
    bool onlyAddButton = !headsAfter.isEmpty();
    for (const QToolButton* b : headsAfter)
        onlyAddButton = onlyAddButton && b->text() == QStringLiteral("+ Attribute");
    check(onlyAddButton, "empty selection rebuilds to the hint state");

    std::cout << (failures ? "FAILURES: " : "ALL PASSED")
              << (failures ? std::to_string(failures) : "") << std::endl;
    return failures ? 1 : 0;
}
