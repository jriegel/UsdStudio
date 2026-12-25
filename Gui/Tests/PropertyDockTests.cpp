// (c)2026 Juergen Riegel, mail@juergen-riegel.net
//
// Widget-level checks for the Properties dock (PropertyDock):
//   * the rebuild after setStage/setPrimPath produces the section headers
//     and editors PrimProperties describes (needs the singleShot coalescing
//     timer, so events are processed),
//   * commits leave the dock through the command request signals: unchecking
//     the authored box fires attrClearRequested, picking a purpose token
//     fires attrSetRequested with the bare token text,
//   * the "+ Add" menu offers the eight Omniverse-style entries, keeps the
//     three placeholder entries disabled, and the TransformOp submenu fires
//     xformAddRequested,
//   * array attributes (mesh points) render as a read-only element count,
//   * a section header toggles its body on press alone (first-click fix),
//   * section headers stretch across the dock like header bars,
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
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QToolButton>
#include <QWidget>

#include <iostream>
#include <iterator>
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

    // Array rows (mesh points) show a plain element count, never contents.
    QLabel* pointsLabel = nullptr;
    for (QLabel* l : dock.findChildren<QLabel*>())
        if (l->text() == QStringLiteral("points"))
            pointsLabel = l;
    check(pointsLabel != nullptr, "mesh points row present");
    if (pointsLabel)
    {
        QLineEdit* view = pointsLabel->parentWidget()->findChild<QLineEdit*>();
        check(view && view->isReadOnly() && view->text() == QStringLiteral("4 values"),
              "points row shows a read-only element count");
    }

    // A section header must react to the press alone: when a focus-out edit
    // commits around the click, the rebuild replaces the button before the
    // release ever lands, so release-based toggling ate the first click.
    QToolButton* imageableHeader = nullptr;
    for (QToolButton* b : dock.findChildren<QToolButton*>(QStringLiteral("propSectionHeader")))
        if (b->text() == QStringLiteral("Imageable"))
            imageableHeader = b;
    check(imageableHeader != nullptr, "Imageable section header found");
    if (imageableHeader)
    {
        QLayoutItem* bodyItem = imageableHeader->parentWidget()->layout()->itemAt(1);
        QWidget* body = bodyItem ? bodyItem->widget() : nullptr;
        check(body && !body->isHidden(), "section body starts expanded");
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 5),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(imageableHeader, &press);
        check(body && body->isHidden(), "pressing the header collapses the section body");
    }

    // ------------------------------------------------------------- Add menu ---

    std::vector<std::pair<QString, QString>> xformAdds;
    QObject::connect(&dock, &PropertyDock::xformAddRequested,
                     [&xformAdds](const QString& p, const QString& op) { xformAdds.push_back({ p, op }); });

    QToolButton* addButton = dock.findChild<QToolButton*>(QStringLiteral("addButton"));
    check(addButton != nullptr && addButton->menu() != nullptr, "the header has a + Add button with a menu");
    if (addButton && addButton->menu())
    {
        const QList<QAction*> entries = addButton->menu()->actions();
        static const char* const expected[] = { "Attribute...", "Reference...", "Payload...",
            "Stage", "Visual Scripting", "Physics", "Rendering", "TransformOp" };
        bool menuOk = entries.size() == std::size(expected);
        for (std::size_t i = 0; i < std::size(expected) && menuOk; ++i)
            menuOk = entries[static_cast<int>(i)]->text() == QLatin1String(expected[i]);
        check(menuOk, "Add menu offers the eight Omniverse-style entries");

        bool placeholdersOff = true, primEntriesOn = true;
        for (const QAction* a : entries)
        {
            const QString t = a->text();
            if (t == QLatin1String("Visual Scripting") || t == QLatin1String("Physics")
                || t == QLatin1String("Rendering"))
                placeholdersOff = placeholdersOff && !a->isEnabled();
            else
                primEntriesOn = primEntriesOn && a->isEnabled();
        }
        check(placeholdersOff, "Visual Scripting/Physics/Rendering are disabled placeholders");
        check(primEntriesOn, "prim-dependent entries are enabled while a prim is shown");

        QAction* xformEntry = nullptr;
        for (QAction* a : entries)
            if (a->text() == QLatin1String("TransformOp"))
                xformEntry = a;
        QMenu* xformMenu = xformEntry ? xformEntry->menu() : nullptr;
        const QList<QAction*> ops = xformMenu ? xformMenu->actions() : QList<QAction*>();
        check(xformMenu != nullptr && ops.size() == 8 && ops.front()->text() == QLatin1String("translate")
                  && ops.back()->text() == QLatin1String("transform"),
              "TransformOp submenu lists the xform.add ops");
        if (!ops.isEmpty())
            ops.front()->trigger();
        check(xformAdds.size() == 1 && xformAdds[0].first == QStringLiteral("/Box")
                  && xformAdds[0].second == QStringLiteral("translate"),
              "TransformOp/translate requests xform.add on the shown prim");
    }

    // --------------------------------------------------- section header bars ---

    dock.resize(320, 600);
    dock.show();
    QCoreApplication::processEvents();
    const auto headerBars = dock.findChildren<QToolButton*>(QStringLiteral("propSectionHeader"));
    bool barsSpanWidth = !headerBars.isEmpty();
    for (const QToolButton* b : headerBars)
        barsSpanWidth = barsSpanWidth
            && b->sizePolicy().horizontalPolicy() == QSizePolicy::Expanding
            && !b->text().isEmpty()
            // An arrow icon alone would hide the title under the default
            // ToolButtonIconOnly style - the text beside the icon must show.
            && b->toolButtonStyle() == Qt::ToolButtonTextBesideIcon
            && b->width() >= dock.width() - 40; // minus dock/scroll margins
    check(barsSpanWidth, "section headers span the full dock width like bars");
    dock.hide();

    // Empty selection -> hint state; only the Add button is left, disabled.
    dock.setPrimPath(SdfPath());
    QCoreApplication::processEvents();
    const auto headsAfter = dock.findChildren<QToolButton*>();
    bool onlyAddButton = !headsAfter.isEmpty();
    for (const QToolButton* b : headsAfter)
        onlyAddButton = onlyAddButton && b->text() == QStringLiteral("+ Add");
    check(onlyAddButton, "empty selection rebuilds to the hint state");
    if (addButton && addButton->menu())
    {
        bool entriesOff = true;
        for (const QAction* a : addButton->menu()->actions())
            if (a->text() != QLatin1String("Visual Scripting") && a->text() != QLatin1String("Physics")
                && a->text() != QLatin1String("Rendering"))
                entriesOff = entriesOff && !a->isEnabled();
        check(entriesOff, "Add-menu entries grey out when no prim is shown");
    }

    std::cout << (failures ? "FAILURES: " : "ALL PASSED")
              << (failures ? std::to_string(failures) : "") << std::endl;
    return failures ? 1 : 0;
}
