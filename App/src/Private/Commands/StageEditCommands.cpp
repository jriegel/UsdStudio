// (c)2024 Juergen Riegel, mail@juergen-riegel.net

#include "../../Public/Commands/StageEditCommands.h"

#include "../../Public/Commands/CommandError.h"
#include "../../Public/Cli/TypedValue.h"
#include "../../Public/Document.h"

#include "pxr/base/gf/quatf.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/payload.h"
#include "pxr/usd/sdf/primSpec.h"
#include "pxr/usd/sdf/reference.h"
#include "pxr/usd/sdf/schema.h"
#include "pxr/usd/sdf/valueTypeName.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/payloads.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/references.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/xformOp.h"
#include "pxr/usd/usdGeom/xformable.h"

PXR_NAMESPACE_USING_DIRECTIVE

namespace
{
UsdStageRefPtr stageOrThrow(Document& document, const char* what)
{
    UsdStageRefPtr stage = document.getStage();
    if (!stage)
        throw CommandError::precondition(std::string("Cannot ") + what + ": no USD stage is open.",
            "Run 'document.open <file>' or 'document.new' first.");
    return stage;
}
} // namespace

// ------------------------------------------------------------------
// PrimDefineCommand
// ------------------------------------------------------------------

PrimDefineCommand::PrimDefineCommand(Document& document, std::string pathText, std::string typeName)
    : document_(document)
    , path_(std::string(pathText))
    , typeName_(std::move(typeName))
{
}

void PrimDefineCommand::execute()
{
    UsdStageRefPtr stage = stageOrThrow(document_, "define a prim");

    if (path_.GetAsString().empty() || path_.GetAsString().front() != '/')
    {
        throw CommandError::invalidValue("Prim path must start with '/': '" + path_.GetAsString() + "'.",
            "Example: prim.define /KITCHEN_LIGHTING_MODEL/Table");
    }
    if (path_.IsAbsoluteRootPath())
    {
        throw CommandError::invalidValue("/ is the pseudo root and always exists.",
            "Define a root prim instead, e.g. prim.define /MyRoot.");
    }

    // Idempotent: an existing prim is only activated when it was inactive.
    if (UsdPrim existing = stage->GetPrimAtPath(path_))
    {
        if (!existing.IsActive())
        {
            previousActive_ = existing.IsActive();
            restoredActivity_ = true;
            if (!existing.SetActive(true))
                throw CommandError::failed("Could not activate prim '" + path_.GetAsString() + "'.",
                    "The stage's edit target may be read-only.");
        }
        return;
    }

    UsdPrim prim = typeName_.empty()
        ? stage->DefinePrim(path_)
        : stage->DefinePrim(path_, TfToken(typeName_));
    if (!prim)
    {
        throw CommandError::failed("Could not define prim '" + path_.GetAsString() + "'.",
            "The parent path may be undefined or ambiguous, or the edit target is not editable.");
    }
    createdPrim_ = true;
}

void PrimDefineCommand::undo()
{
    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    if (createdPrim_)
    {
        stage->RemovePrim(path_);
        return;
    }

    if (restoredActivity_)
    {
        if (UsdPrim prim = stage->GetPrimAtPath(path_))
            prim.SetActive(previousActive_);
    }
}

std::string PrimDefineCommand::description() const
{
    if (createdPrim_)
        return "Define " + path_.GetAsString() + (typeName_.empty() ? std::string() : " as " + typeName_);
    if (restoredActivity_)
        return "Activate " + path_.GetAsString();
    return "Ensure " + path_.GetAsString();
}

// ------------------------------------------------------------------
// AttrSetCommand
// ------------------------------------------------------------------

AttrSetCommand::AttrSetCommand(Document& document, std::string primPathText, std::string attrNameText,
    std::string valueText, std::string typeName)
    : document_(document)
    , primPath_(std::string(primPathText))
    , attrName_(std::string(attrNameText))
    , valueText_(std::move(valueText))
    , typeName_(std::move(typeName))
{
}

void AttrSetCommand::execute()
{
    UsdStageRefPtr stage = stageOrThrow(document_, "set an attribute");

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (!prim)
    {
        throw CommandError::notFound("No prim at path '" + primPath_.GetAsString() + "'.",
            "Try 'stage.find <name>' or 'stage.children /' to locate the prim.");
    }

    UsdAttribute attr = prim.GetAttribute(attrName_);
    if (!attr)
    {
        if (typeName_.empty())
        {
            throw CommandError::notFound("Prim '" + primPath_.GetAsString() + "' has no attribute '" +
                attrName_.GetString() + "'.",
                "Add a value type to create it, e.g. 'attr.set " + primPath_.GetAsString() + " " +
                attrName_.GetString() + " 1,2,3 float3'. See 'attr.list " + primPath_.GetAsString() + "'.");
        }

        const SdfValueTypeName type = UsdStudio::Cli::findValueType(typeName_);
        if (!type)
        {
            throw CommandError::invalidValue("Unknown USD value type '" + typeName_ + "'.",
                "Argument order is: 'attr.set <path> <attrName> <value> [typeName]'. "
                "Run 'usdstudio attr.types' for the supported types.");
        }

        attr = prim.CreateAttribute(attrName_, type);
        if (!attr)
        {
            throw CommandError::failed("Could not create attribute '" + attrName_.GetString() + "' on '" +
                primPath_.GetAsString() + "'.", "The edit target may be read-only.");
        }
        createdAttribute_ = true;
    }

    // Without an explicit type the attribute's own type drives the literal
    // syntax, so 'attr.set /p xRes 32' works without repeating "int".
    const std::string typeText = typeName_.empty() ? attr.GetTypeName().GetAsToken().GetString() : typeName_;
    const VtValue value = UsdStudio::Cli::parseTypedValue(typeText, valueText_);

    attr.Get(&previousValue_); // false = no value opinion yet
    hadPreviousValue_ = !previousValue_.IsEmpty();

    if (!attr.Set(value))
    {
        throw CommandError::failed("USD refused to set '" + attrName_.GetString() + "' on '" +
            primPath_.GetAsString() + "'.",
            "The literal must match the attribute type '" + attr.GetTypeName().GetAsToken().GetString() + "'.");
    }
}

void AttrSetCommand::undo()
{
    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (!prim)
        return;

    if (createdAttribute_)
    {
        prim.RemoveProperty(attrName_);
        return;
    }

    UsdAttribute attr = prim.GetAttribute(attrName_);
    if (!attr)
        return;

    if (hadPreviousValue_)
        attr.Set(previousValue_);
    else
        attr.ClearDefault(); // back to "no authored value"
}

std::string AttrSetCommand::description() const
{
    return "Set " + primPath_.GetAsString() + "." + attrName_.GetString() + " = " + valueText_;
}

// ------------------------------------------------------------------
// AttrClearCommand
// ------------------------------------------------------------------

AttrClearCommand::AttrClearCommand(Document& document, std::string primPathText, std::string attrNameText)
    : document_(document)
    , primPath_(std::string(primPathText))
    , attrName_(std::string(attrNameText))
{
}

void AttrClearCommand::execute()
{
    UsdStageRefPtr stage = stageOrThrow(document_, "clear an attribute");

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (!prim)
    {
        throw CommandError::notFound("No prim at path '" + primPath_.GetAsString() + "'.",
            "Try 'stage.find <name>' or 'stage.children /' to locate the prim.");
    }

    UsdAttribute attr = prim.GetAttribute(attrName_);
    if (!attr)
    {
        throw CommandError::notFound("Prim '" + primPath_.GetAsString() + "' has no attribute '" +
            attrName_.GetString() + "'.",
            "Run 'attr.list " + primPath_.GetAsString() + "'.");
    }

    if (!attr.HasAuthoredValue())
    {
        throw CommandError::precondition(
            "Attribute '" + attrName_.GetString() + "' on '" + primPath_.GetAsString() +
            "' has no authored value to clear.",
            "Only locally authored values can be cleared; the rest already come from the schema.");
    }

    // Capture the composed value so undo can restore it exactly.
    attr.Get(&previousValue_);
    hadValue_ = !previousValue_.IsEmpty();
    previousType_ = attr.GetTypeName();

    if (static_cast<bool>(prim.GetPrimDefinition().GetAttributeDefinition(attrName_)))
    {
        // Schema-backed: keep the attribute, drop the value opinion so the
        // default shows again (the Properties dock checkbox unchecks).
        if (!attr.Clear())
        {
            throw CommandError::failed("Could not clear '" + attrName_.GetString() + "' on '" +
                primPath_.GetAsString() + "'.", "The edit target may be read-only.");
        }
    }
    else
    {
        // Custom attribute: unauthoring removes it entirely.
        removedAttribute_ = true;
        if (!prim.RemoveProperty(attrName_))
        {
            throw CommandError::failed("Could not remove '" + attrName_.GetString() + "' from '" +
                primPath_.GetAsString() + "'.", "The edit target may be read-only.");
        }
    }
}

void AttrClearCommand::undo()
{
    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (!prim)
        return;

    if (removedAttribute_)
    {
        UsdAttribute attr = prim.CreateAttribute(attrName_, previousType_);
        if (attr && hadValue_)
            attr.Set(previousValue_);
        return;
    }

    UsdAttribute attr = prim.GetAttribute(attrName_);
    if (attr && hadValue_)
        attr.Set(previousValue_);
}

std::string AttrClearCommand::description() const
{
    return "Clear " + primPath_.GetAsString() + "." + attrName_.GetString();
}

// ------------------------------------------------------------------
// ReferenceAddCommand / PayloadAddCommand
// ------------------------------------------------------------------

namespace
{
// USD asset identifiers always use '/'; accept Windows paths from callers.
void normalizeAssetPath(std::string& assetPath)
{
    for (char& c : assetPath)
        if (c == '\\')
            c = '/';
}

UsdPrim primOrThrow(UsdStage& stage, const SdfPath& primPath)
{
    UsdPrim prim = stage.GetPrimAtPath(primPath);
    if (!prim)
    {
        throw CommandError::notFound("No prim at path '" + primPath.GetAsString() + "'.",
            "Try 'stage.find <name>' or 'stage.children /' to locate the prim.");
    }
    return prim;
}

// True when the prim's own prim spec already lists an entry with this asset
// path in the given listOp metadata field (references or payloads). This is
// deliberately local: that is the same spec the Add* calls write to.
bool authorsAssetPath(UsdStage& stage, const SdfPath& primPath, const TfToken& fieldName,
    const std::string& assetPath)
{
    // The Add* calls write to the prim spec in the current edit target layer,
    // so that is the only place a duplicate can come from.
    SdfPrimSpecHandle spec = stage.GetEditTarget().GetLayer()->GetPrimAtPath(primPath);
    if (!spec)
        return false;

    const VtValue info = spec->GetInfo(fieldName);
    if (info.IsHolding<SdfReferenceVector>())
    {
        for (const SdfReference& ref : info.UncheckedGet<SdfReferenceVector>())
            if (ref.GetAssetPath() == assetPath)
                return true;
    }
    else if (info.IsHolding<SdfReferenceListOp>())
    {
        const SdfReferenceListOp& listOp = info.UncheckedGet<SdfReferenceListOp>();
        for (const SdfReference& ref : listOp.GetAppliedItems())
            if (ref.GetAssetPath() == assetPath)
                return true;
    }
    else if (info.IsHolding<SdfPayloadVector>())
    {
        for (const SdfPayload& payload : info.UncheckedGet<SdfPayloadVector>())
            if (payload.GetAssetPath() == assetPath)
                return true;
    }
    else if (info.IsHolding<SdfPayloadListOp>())
    {
        const SdfPayloadListOp& listOp = info.UncheckedGet<SdfPayloadListOp>();
        for (const SdfPayload& payload : listOp.GetAppliedItems())
            if (payload.GetAssetPath() == assetPath)
                return true;
    }
    return false;
}
} // namespace

ReferenceAddCommand::ReferenceAddCommand(Document& document, std::string primPathText,
    std::string assetPathText)
    : document_(document)
    , primPath_(std::string(primPathText))
    , assetPath_(std::move(assetPathText))
{
}

void ReferenceAddCommand::execute()
{
    if (assetPath_.empty())
    {
        throw CommandError::invalidValue("The reference file name is empty.",
            "Usage: reference.add <primPath> <file.usd>");
    }
    normalizeAssetPath(assetPath_);

    UsdStageRefPtr stage = stageOrThrow(document_, "add a reference");
    UsdPrim prim = primOrThrow(*stage, primPath_);

    if (authorsAssetPath(*stage, primPath_, SdfFieldKeys->References, assetPath_))
    {
        throw CommandError::precondition("Prim '" + primPath_.GetAsString() +
                "' already references '" + assetPath_ + "'.",
            "Remove the reference through history, or reference a different file.");
    }

    if (!prim.GetReferences().AddReference(assetPath_))
    {
        throw CommandError::failed("Could not add the reference to '" + assetPath_ + "'.",
            "The stage's edit target may be read-only.");
    }
    added_ = true;
}

void ReferenceAddCommand::undo()
{
    if (!added_)
        return;

    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (prim)
        prim.GetReferences().RemoveReference(SdfReference(assetPath_));
}

std::string ReferenceAddCommand::description() const
{
    return "Reference " + assetPath_ + " into " + primPath_.GetAsString();
}

PayloadAddCommand::PayloadAddCommand(Document& document, std::string primPathText,
    std::string assetPathText)
    : document_(document)
    , primPath_(std::string(primPathText))
    , assetPath_(std::move(assetPathText))
{
}

void PayloadAddCommand::execute()
{
    if (assetPath_.empty())
    {
        throw CommandError::invalidValue("The payload file name is empty.",
            "Usage: payload.add <primPath> <file.usd>");
    }
    normalizeAssetPath(assetPath_);

    UsdStageRefPtr stage = stageOrThrow(document_, "add a payload");
    UsdPrim prim = primOrThrow(*stage, primPath_);

    if (authorsAssetPath(*stage, primPath_, SdfFieldKeys->Payload, assetPath_))
    {
        throw CommandError::precondition("Prim '" + primPath_.GetAsString() +
                "' already payloads '" + assetPath_ + "'.",
            "Remove the payload through history, or payload a different file.");
    }

    if (!prim.GetPayloads().AddPayload(assetPath_))
    {
        throw CommandError::failed("Could not add the payload to '" + assetPath_ + "'.",
            "The stage's edit target may be read-only.");
    }
    added_ = true;
}

void PayloadAddCommand::undo()
{
    if (!added_)
        return;

    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (prim)
        prim.GetPayloads().RemovePayload(SdfPayload(assetPath_));
}

std::string PayloadAddCommand::description() const
{
    return "Payload " + assetPath_ + " into " + primPath_.GetAsString();
}

// ------------------------------------------------------------------
// XformAddCommand
// ------------------------------------------------------------------

namespace
{
// Maps a UsdGeom transform op type to its attribute type and identity value.
bool xformOpTypeAndIdentity(const std::string& opType, SdfValueTypeName& type, VtValue& identity)
{
    if (opType == "translate")
    {
        type = SdfValueTypeNames->Point3f;
        identity = VtValue(GfVec3f(0.0f, 0.0f, 0.0f));
        return true;
    }
    if (opType == "rotateX" || opType == "rotateY" || opType == "rotateZ")
    {
        type = SdfValueTypeNames->Float;
        identity = VtValue(0.0f);
        return true;
    }
    if (opType == "rotateXYZ" || opType == "rotateYXZ" || opType == "rotateXZY" ||
        opType == "rotateZYX" || opType == "rotateZXY" || opType == "rotateYZX")
    {
        type = SdfValueTypeNames->Point3f;
        identity = VtValue(GfVec3f(0.0f, 0.0f, 0.0f));
        return true;
    }
    if (opType == "rotateOrientation" || opType == "orient")
    {
        type = SdfValueTypeNames->Quatf;
        identity = VtValue(GfQuatf(1.0f, 0.0f, 0.0f, 0.0f));
        return true;
    }
    if (opType == "scale")
    {
        type = SdfValueTypeNames->Vector3f;
        identity = VtValue(GfVec3f(1.0f, 1.0f, 1.0f));
        return true;
    }
    if (opType == "transform")
    {
        type = SdfValueTypeNames->Matrix4d;
        identity = VtValue(GfMatrix4d(1.0));
        return true;
    }
    return false;
}
} // namespace

XformAddCommand::XformAddCommand(Document& document, std::string primPathText, std::string opType,
    std::string opSuffix)
    : document_(document)
    , primPath_(std::string(primPathText))
    , opType_(std::move(opType))
    , opSuffix_(std::move(opSuffix))
{
    // Build the op name here so the history description is correct even
    // before execute() runs.
    std::string name = "xformOp:" + opType_;
    if (!opSuffix_.empty())
        name += ":" + opSuffix_;
    attrName_ = TfToken(name);
}

void XformAddCommand::execute()
{
    UsdStageRefPtr stage = stageOrThrow(document_, "add a transform op");
    UsdPrim prim = primOrThrow(*stage, primPath_);

    SdfValueTypeName type;
    VtValue identity;
    if (!xformOpTypeAndIdentity(opType_, type, identity))
    {
        throw CommandError::invalidValue("Unknown transform op type '" + opType_ + "'.",
            "Known types: translate, rotateX, rotateY, rotateZ, rotateXYZ (and the five other "
            "permutations), rotateOrientation, orient, scale, transform. Pass an optional "
            "opSuffix to stack repeats of the same type.");
    }

    // A plain translate is authored as a double3 through the schema, mirroring
    // UsdGeomXformable::AddTranslateOp(); PrimTranslateCommand (which reuses
    // any plain xformOp:translate op regardless of attribute type) then reads
    // it back as GfVec3d, so both commands agree on the op they share.
    const bool plainTranslate = (opType_ == "translate" && opSuffix_.empty());
    if (plainTranslate)
    {
        type = SdfValueTypeNames->Double3;
        identity = VtValue(GfVec3d(0.0, 0.0, 0.0));
    }

    if (prim.GetAttribute(attrName_))
    {
        throw CommandError::precondition("Prim '" + primPath_.GetAsString() + "' already has '" +
                attrName_.GetString() + "'.",
            "Pass an opSuffix to stack a second " + opType_ + " op, or use 'attr.set' to change "
            "the existing one.");
    }

    if (!prim.IsA<UsdGeomXformable>())
    {
        throw CommandError::precondition("Prim '" + primPath_.GetAsString() +
                "' is not transformable (its schema does not inherit Xformable).",
            "Host the transform on an 'Xform' prim, e.g. 'prim.define <path> Xform'.");
    }

    UsdGeomXformable xformable(prim);
    UsdAttribute orderAttr = xformable.GetXformOpOrderAttr();
    if (!orderAttr)
    {
        throw CommandError::failed("Could not access the xformOpOrder attribute.",
            "Report this as an internal error.");
    }

    hadPreviousOrder_ = orderAttr.HasAuthoredValue();
    if (hadPreviousOrder_)
        orderAttr.Get(&previousOrder_);

    UsdAttribute opAttr;
    if (plainTranslate)
    {
        // AddTranslateOp() creates the attribute (double3) and appends it to
        // xformOpOrder, but the value stays unauthored; the identity below
        // fills that in, so the stage stays renderable.
        opAttr = xformable.AddTranslateOp();
    }
    else
    {
        opAttr = prim.CreateAttribute(attrName_, type);
    }
    if (!opAttr)
    {
        throw CommandError::failed("Could not create attribute '" + attrName_.GetString() + "'.",
            "The stage's edit target may be read-only.");
    }
    createdOpAttr_ = true;

    if (!opAttr.Set(identity))
    {
        if (plainTranslate)
        {
            // Undo the schema's order append.
            if (hadPreviousOrder_)
                orderAttr.Set(previousOrder_);
            else
                orderAttr.ClearDefault();
            prim.RemoveProperty(attrName_);
        }
        else
        {
            prim.RemoveProperty(attrName_);
        }
        createdOpAttr_ = false;
        throw CommandError::failed("Could not set the identity value on '" +
                attrName_.GetString() + "'.",
            "Report this as an internal error.");
    }

    if (!plainTranslate)
    {
        VtTokenArray order = previousOrder_;
        order.push_back(attrName_);
        if (!orderAttr.Set(order))
        {
            prim.RemoveProperty(attrName_);
            createdOpAttr_ = false;
            throw CommandError::failed("Could not update xformOpOrder.",
                "The stage's edit target may be read-only.");
        }
    }
}

void XformAddCommand::undo()
{
    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(primPath_);
    if (!prim)
        return;

    if (createdOpAttr_)
        prim.RemoveProperty(attrName_);

    UsdAttribute orderAttr = prim.GetAttribute(TfToken("xformOpOrder"));
    if (!orderAttr)
        return;

    if (hadPreviousOrder_)
        orderAttr.Set(previousOrder_);
    else
        orderAttr.Clear();
}

std::string XformAddCommand::description() const
{
    return "Add " + attrName_.GetString() + " to " + primPath_.GetAsString();
}

// ------------------------------------------------------------------
// PrimTranslateCommand
// ------------------------------------------------------------------

namespace
{
// The op this command authors: plain translate, no suffix.
constexpr const char* translateOpName = "xformOp:translate";
} // namespace

PrimTranslateCommand::PrimTranslateCommand(Document& document, std::string pathText, GfVec3d translate)
    : document_(document)
    , path_(std::string(pathText))
    , value_(translate)
{
}

void PrimTranslateCommand::execute()
{
    UsdStageRefPtr stage = stageOrThrow(document_, "translate a prim");

    if (!path_.IsAbsolutePath() || path_.IsAbsoluteRootPath())
    {
        throw CommandError::invalidValue("Prim path must be an absolute prim path other than '/': '" +
                path_.GetAsString() + "'.",
            "Example: prim.translate /Kitchen_set/Table 1 0 0");
    }

    UsdPrim prim = stage->GetPrimAtPath(path_);
    if (!prim)
    {
        throw CommandError::notFound("No prim at path '" + path_.GetAsString() + "'.",
            "Try 'stage.find <name>' or 'stage.children /' to locate the prim.");
    }

    UsdGeomXformable xformable(prim);

    // Reuse an existing plain translate op so repeated moves do not stack ops.
    bool resetsXformStack = false;
    UsdGeomXformOp op;
    for (const UsdGeomXformOp& existing : xformable.GetOrderedXformOps(&resetsXformStack))
    {
        if (existing.GetName() == TfToken(translateOpName))
        {
            op = existing;
            break;
        }
    }

    if (!op)
    {
        // Remember the order so undo can remove the op from the stack again.
        UsdAttribute orderAttr = xformable.GetXformOpOrderAttr();
        hadPreviousOrder_ = orderAttr.Get(&previousOrder_);
        op = xformable.AddTranslateOp();
        if (!op)
        {
            throw CommandError::failed("Could not add a translate op to '" + path_.GetAsString() + "'.",
                "The prim may not be a transformable type, or the edit target is read-only.");
        }
        createdOp_ = true;
    }

    hadPreviousValue_ = op.Get(&previousValue_);

    // Route through the non-template UsdAttribute::Set(const VtValue&)
    // instead of UsdGeomXformOp::Set: the command reuses whatever plain
    // translate op the prim already carries, which can be a custom point3f
    // created by XformAddCommand (a double3 would be rejected by
    // CanRepresent), and the VtValue path composes correctly for either.
    if (!op.GetAttr().Set(VtValue(value_)))
    {
        throw CommandError::failed("USD refused to set the translate op on '" + path_.GetAsString() + "'.",
            "The prim may be in a read-only layer.");
    }
}

void PrimTranslateCommand::undo()
{
    UsdStageRefPtr stage = document_.getStage();
    if (!stage)
        return;

    UsdPrim prim = stage->GetPrimAtPath(path_);
    if (!prim)
        return;

    if (createdOp_)
    {
        UsdGeomXformable xformable(prim);
        UsdAttribute orderAttr = xformable.GetXformOpOrderAttr();
        if (hadPreviousOrder_)
            orderAttr.Set(previousOrder_);
        else
            orderAttr.ClearDefault();

        prim.RemoveProperty(TfToken(translateOpName));
        return;
    }

    UsdAttribute attr = prim.GetAttribute(TfToken(translateOpName));
    if (!attr)
        return;

    if (hadPreviousValue_)
        attr.Set(VtValue(GfVec3d(previousValue_)));
    else
        attr.ClearDefault();
}

std::string PrimTranslateCommand::description() const
{
    return "Translate " + path_.GetAsString() + " to (" + TfStringPrintf("%g, %g, %g",
        value_[0], value_[1], value_[2]) + ")";
}
