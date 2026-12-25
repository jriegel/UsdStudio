// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Properties/PropertyDock.h"
#include "../../Public/Properties/PrimProperties.h"

#include <Cli/TypedValue.h>

#include <pxr/usd/usd/prim.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

// Which editor widget an entry gets, derived from the type name and the
// text PrimProperties produced (all of it parseable by the CLI grammar).
enum class Kind { Bool, Combo, Int, Double, Tuple, String, Token, Text };

Kind classify(const PrimProperties::Entry& entry, const QString& initialText)
{
    if (!entry.allowedTokens.empty())
        return Kind::Combo;

    const std::string& t = entry.typeName;
    if (t == "bool")
        return Kind::Bool;
    if (t == "int" || t == "uint" || t == "int64" || t == "uint64")
        return Kind::Int;
    if (t == "float" || t == "double")
        return Kind::Double;
    if (t == "string" || t == "asset")
        return Kind::String;
    if (t == "token" || t == "uniform token")
        return Kind::Token;

    // Fixed-length numeric tuples render as "(a, b, ...)": one spin box per
    // component. Anything else (arrays, matrices, ...) edits the raw text.
    if (t.find('[') == std::string::npos && initialText.startsWith('(')
        && (t.find("int") != std::string::npos || t.find("uint") != std::string::npos
            || t.find("float") != std::string::npos || t.find("double") != std::string::npos
            || t.find("point") != std::string::npos || t.find("normal") != std::string::npos
            || t.find("vector") != std::string::npos || t.find("color") != std::string::npos
            || t.find("quat") != std::string::npos || t.find("texcoord") != std::string::npos))
        return Kind::Tuple;

    return Kind::Text;
}

// The text an editor starts from: the authored value, else the schema
// default; empty means "no value yet".
QString initialTextOf(const PrimProperties::Entry& entry)
{
    const std::string& text = entry.authored ? entry.valueText : entry.defaultText;
    return QString::fromStdString(text);
}

// "(1, 2, 3)" -> ["1","2","3"]; returns false when the text is not a plain
// parenthesised comma list of numbers.
bool splitTuple(const QString& text, QStringList& parts)
{
    const QString trimmed = text.trimmed();
    if (!trimmed.startsWith('(') || !trimmed.endsWith(')'))
        return false;
    const QStringList fields = trimmed.mid(1, trimmed.size() - 2).split(',');
    for (const QString& f : fields)
    {
        bool ok = false;
        f.trimmed().toDouble(&ok);
        if (!ok)
            return false;
    }
    parts = fields;
    return true;
}

// Turn editor text back into a quoted CLI string literal.
QString quoteStringLiteral(const QString& raw)
{
    QString escaped = raw;
    escaped.replace('\\', "\\\\").replace('"', "\\\"");
    return '"' + escaped + '"';
}

// Unquote a CLI string/asset literal for display; bare words pass through.
QString unquoteStringLiteral(const QString& text)
{
    if (text.size() >= 2 && text.startsWith('"') && text.endsWith('"'))
    {
        QString inner = text.mid(1, text.size() - 2);
        inner.replace("\\\"", "\"").replace("\\\\", "\\");
        return inner;
    }
    return text;
}

// A first value the Add Attribute dialog offers: the literal that first
// parses for the type, so the dialog usually needs no retyping.
QString defaultLiteralFor(const QString& type)
{
    static const char* candidates[] = { "0", "false", "0, 0, 0", "0, 0, 0, 0",
        "(0, 0, 0, 0)", "1, 0, 0, 0", "0, 0, 0", "" };
    for (const char* candidate : candidates)
    {
        try
        {
            UsdStudio::Cli::parseTypedValue(type.toStdString(), candidate);
            return QString::fromUtf8(candidate);
        }
        catch (const std::exception&)
        {
        }
    }
    return {};
}

// The transform ops "xform.add" understands, in TransformOp submenu order.
const char* const kXformOps[] = { "translate", "rotateX", "rotateY", "rotateZ",
    "rotateXYZ", "orient", "scale", "transform" };

} // namespace

PropertyDock::PropertyDock(QWidget* parent)
    : QWidget(parent)
{
    outerLayout_ = new QVBoxLayout(this);
    outerLayout_->setContentsMargins(4, 4, 4, 4);
    outerLayout_->setSpacing(4);

    // Section headers render as full-width bars (Isaac Sim style); the
    // widget itself sizes them via an expanding horizontal size policy.
    setStyleSheet(QStringLiteral(
        "QToolButton#propSectionHeader {"
        "  background: palette(mid);"
        "  border: none;"
        "  padding: 5px 8px;"
        "  font-weight: bold;"
        "  text-align: left;"
        "}"
        "QToolButton#propSectionHeader:hover { background: palette(dark); }"));

    // Sticky header: which prim is shown, and the Add menu.
    QWidget* header = makeHeader();
    outerLayout_->addWidget(header);

    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    content_ = new QWidget(scroll_);
    scroll_->setWidget(content_);
    outerLayout_->addWidget(scroll_, 1);
}

QWidget* PropertyDock::makeHeader()
{
    QWidget* header = new QWidget(this);
    QHBoxLayout* lay = new QHBoxLayout(header);
    lay->setContentsMargins(0, 0, 0, 0);

    QLabel* title = new QLabel(QStringLiteral("prim"), header);
    title->setObjectName("propDockPrim");
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(title, 1);

    // Omniverse-style "Add" menu: attributes, references, payloads, the
    // stage up-axis and transform ops; the metadata/schema presets are
    // placeholders until their commands exist.
    QToolButton* addButton = new QToolButton(header);
    addButton->setObjectName(QStringLiteral("addButton"));
    addButton->setText(QStringLiteral("+ Add"));
    addButton->setToolTip(QStringLiteral("Add to the selected prim"));
    addButton->setPopupMode(QToolButton::InstantPopup);

    QMenu* menu = new QMenu(addButton);

    actAttribute_ = menu->addAction(QStringLiteral("Attribute..."));
    actAttribute_->setToolTip(QStringLiteral("Add a custom attribute (created on first commit)"));
    connect(actAttribute_, &QAction::triggered, this, &PropertyDock::promptAddAttribute);

    actReference_ = menu->addAction(QStringLiteral("Reference..."));
    actReference_->setToolTip(QStringLiteral("Add a file reference to this prim"));
    connect(actReference_, &QAction::triggered, this, [this]() {
        const QString file = promptAssetPath(QStringLiteral("Add Reference"));
        if (!file.isEmpty())
            Q_EMIT referenceAddRequested(QString::fromStdString(path_.GetAsString()), file);
    });

    actPayload_ = menu->addAction(QStringLiteral("Payload..."));
    actPayload_->setToolTip(QStringLiteral("Add a USD payload to this prim"));
    connect(actPayload_, &QAction::triggered, this, [this]() {
        const QString file = promptAssetPath(QStringLiteral("Add Payload"));
        if (!file.isEmpty())
            Q_EMIT payloadAddRequested(QString::fromStdString(path_.GetAsString()), file);
    });

    QMenu* stageMenu = menu->addMenu(QStringLiteral("Stage"));
    stageMenu->setToolTipsVisible(true);
    for (const char* axis : { "Y", "Z" })
    {
        QAction* axisAction = stageMenu->addAction(QStringLiteral("Set Up Axis %1").arg(QLatin1String(axis)));
        axisAction->setToolTip(QStringLiteral("Author the stage upAxis on the default prim"));
        connect(axisAction, &QAction::triggered, this, [this, axis]() {
            const UsdPrim defaultPrim = stage_ ? stage_->GetDefaultPrim() : UsdPrim();
            if (!defaultPrim)
            {
                QMessageBox::information(this, QStringLiteral("Set Up Axis"),
                    QStringLiteral("The stage has no default prim to author upAxis on."));
                return;
            }
            Q_EMIT attrSetRequested(QString::fromStdString(defaultPrim.GetPath().GetAsString()),
                QStringLiteral("upAxis"), QString::fromLatin1(axis), QStringLiteral("token"));
        });
    }
    actStage_ = stageMenu->menuAction();

    for (const char* placeholder : { "Visual Scripting", "Physics", "Rendering" })
    {
        QAction* action = menu->addAction(QString::fromLatin1(placeholder));
        action->setEnabled(false);
        action->setToolTip(QStringLiteral("Not available yet in USDStudio"));
    }

    QMenu* xformMenu = menu->addMenu(QStringLiteral("TransformOp"));
    xformMenu->setToolTipsVisible(true);
    for (const char* op : kXformOps)
    {
        QAction* opAction = xformMenu->addAction(QString::fromLatin1(op));
        opAction->setToolTip(QStringLiteral("Add an xformOp:%1 op with its identity value").arg(QLatin1String(op)));
        connect(opAction, &QAction::triggered, this, [this, op]() {
            Q_EMIT xformAddRequested(QString::fromStdString(path_.GetAsString()), QString::fromLatin1(op));
        });
    }
    actXform_ = xformMenu->menuAction();

    addButton->setMenu(menu);
    updateAddMenuState();
    lay->addWidget(addButton);

    return header;
}

void PropertyDock::setStage(const UsdStageRefPtr& stage)
{
    stage_ = stage;
    scheduleRebuild();
}

void PropertyDock::setPrimPath(const SdfPath& path)
{
    if (path_ == path)
        return;
    path_ = path;
    scheduleRebuild();
}

void PropertyDock::setSelectionCount(int count)
{
    if (selectionCount_ == count)
        return;
    selectionCount_ = count;
    scheduleRebuild();
}

void PropertyDock::scheduleRebuild()
{
    if (rebuildPending_)
        return;
    rebuildPending_ = true;
    // A command, the selection echo and the history refresh all land in one
    // event-loop turn; rebuilding once afterwards also keeps editors alive
    // across their own commit signal.
    QTimer::singleShot(0, this, [this]() {
        rebuildPending_ = false;
        rebuild();
    });
}

void PropertyDock::rebuild()
{
    updateAddMenuState();

    // Reflect the prim we are showing in the sticky header.
    if (QWidget* header = outerLayout_->itemAt(0) ? outerLayout_->itemAt(0)->widget() : nullptr)
    {
        if (QLabel* title = header->findChild<QLabel*>(QStringLiteral("propDockPrim")))
        {
            if (path_.IsEmpty())
                title->setText(QStringLiteral("(no prim selected)"));
            else
            {
                std::string typeName;
                if (stage_)
                {
                    const UsdPrim prim = stage_->GetPrimAtPath(path_);
                    if (prim)
                        typeName = prim.GetTypeName().GetString();
                }
                QString text = QString::fromStdString(path_.GetAsString());
                if (!typeName.empty())
                    text += QStringLiteral("  [%1]").arg(QString::fromStdString(typeName));
                if (selectionCount_ > 1)
                    text += QStringLiteral("  (+%1 more selected)").arg(selectionCount_ - 1);
                title->setText(text);
            }
        }
    }

    QWidget* old = content_;
    QWidget* content = new QWidget(scroll_);
    QVBoxLayout* lay = new QVBoxLayout(content);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    const QString pathText = QString::fromStdString(path_.GetAsString());
    UsdPrim prim = (stage_ && !path_.IsEmpty()) ? stage_->GetPrimAtPath(path_) : UsdPrim();
    if (!prim)
    {
        QLabel* hint = new QLabel(path_.IsEmpty()
            ? QStringLiteral("Select a prim in the Scene Graph or viewport to edit its properties.")
            : QStringLiteral("Prim %1 is not on this stage anymore.").arg(pathText), content);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: palette(mid);"));
        lay->addWidget(hint);
    }
    else
    {
        for (const PrimProperties::Section& section : PrimProperties::buildSections(prim))
        {
            if (!section.entries.empty())
                lay->addWidget(makeSection(section));
        }
    }

    lay->addStretch(1);

    scroll_->takeWidget();
    content_ = content;
    scroll_->setWidget(content);
    old->deleteLater();
}

QWidget* PropertyDock::makeSection(const PrimProperties::Section& section)
{
    QWidget* box = new QWidget(content_);
    QVBoxLayout* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);

    const QString title = QString::fromStdString(section.title);
    QToolButton* header = new QToolButton(box);
    header->setObjectName(QStringLiteral("propSectionHeader"));
    header->setText(title);
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); // arrow alone would hide text
    header->setArrowType(collapsed_.contains(title) ? Qt::RightArrow : Qt::DownArrow);
    // Never take focus: clicking a header must not steal it from a dirty
    // editor (a focus-out commit would rebuild the dock mid-click).
    header->setFocusPolicy(Qt::NoFocus);
    // The stylesheet paints it as a bar; stretching it spans the dock width.
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QWidget* body = new QWidget(box);
    QVBoxLayout* bodyLay = new QVBoxLayout(body);
    bodyLay->setContentsMargins(8, 0, 0, 0);
    bodyLay->setSpacing(2);

    const QString pathText = QString::fromStdString(path_.GetAsString());
    for (const PrimProperties::Entry& entry : section.entries)
        bodyLay->addWidget(makeRow(pathText, entry));

    body->setVisible(!collapsed_.contains(title));
    // Toggle on *press*, not release: a commit triggered around the press
    // rebuilds the dock content, and a checkable button whose release never
    // lands would eat the first click.
    connect(header, &QToolButton::pressed, this, [this, body, header, title]() {
        const bool open = collapsed_.remove(title) > 0; // was collapsed -> open
        if (!open)
            collapsed_.insert(title);
        body->setVisible(open);
        header->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    });

    lay->addWidget(header);
    lay->addWidget(body);
    return box;
}

QWidget* PropertyDock::makeRow(const QString& pathText, const PrimProperties::Entry& entry)
{
    QWidget* row = new QWidget(content_);
    QHBoxLayout* lay = new QHBoxLayout(row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    const QString name = QString::fromStdString(entry.name);
    const QString displayName = QString::fromStdString(entry.displayName);
    const QString typeName = QString::fromStdString(entry.typeName);

    // The authoring checkbox (Isac Sim style): checked = locally authored;
    // unchecking runs "attr.clear" on the undo stack.
    QCheckBox* authored = new QCheckBox(row);
    authored->setChecked(entry.authored);
    authored->setEnabled(entry.authored && entry.editable);
    authored->setToolTip(entry.authored
        ? QStringLiteral("Authored - uncheck to revert to the schema default")
        : QStringLiteral("Not authored - editing creates a value here"));
    connect(authored, &QCheckBox::toggled, this, [this, pathText, name](bool on) {
        if (!on)
            Q_EMIT attrClearRequested(pathText, name);
    });
    lay->addWidget(authored);

    QLabel* label = new QLabel(displayName, row);
    label->setMinimumWidth(140);
    label->setMaximumWidth(170);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse); // copy long names
    label->setToolTip(entry.relationship ? name + QStringLiteral("\n(relationships are read-only)")
                                        : (name + "\n" + typeName));
    lay->addWidget(label);

    const QString initial = initialTextOf(entry);

    if (!entry.editable)
    {
        const bool noValue = entry.array && entry.arrayCount == 0;
        const QString text = entry.array
            ? (noValue
                   ? QStringLiteral("(no value)")
                   : QStringLiteral("%1 value%2")
                         .arg(static_cast<qulonglong>(entry.arrayCount))
                         .arg(entry.arrayCount == 1 ? QString() : QStringLiteral("s")))
            : initial;
        QLineEdit* view = new QLineEdit(text, row);
        view->setReadOnly(true);
        view->setFrame(false);
        view->setToolTip(entry.relationship
            ? QStringLiteral("Relationship targets - edit through the CLI for now")
            : entry.array
                ? QStringLiteral("Array attribute (%1 elements) - edit through Python or the CLI")
                      .arg(static_cast<qulonglong>(entry.arrayCount))
                : QStringLiteral("Editing this type is not supported in the dock"));
        lay->addWidget(view, 1);
        return row;
    }

    const Kind kind = classify(entry, initial);
    auto commitSet = [this, pathText, name, typeName](const QString& text) {
        Q_EMIT attrSetRequested(pathText, name, text, typeName);
    };

    switch (kind)
    {
    case Kind::Bool:
    {
        QCheckBox* box = new QCheckBox(row);
        box->setChecked(initial.trimmed() == QLatin1String("true"));
        connect(box, &QCheckBox::toggled, this, [commitSet](bool on) {
            commitSet(on ? QStringLiteral("true") : QStringLiteral("false"));
        });
        lay->addWidget(box, 1);
        break;
    }
    case Kind::Combo:
    {
        QComboBox* combo = new QComboBox(row);
        for (const std::string& token : entry.allowedTokens)
            combo->addItem(QString::fromStdString(token));
        combo->setCurrentText(initial);
        // Connected after the initial text is set, so only a real user
        // choice commits; the text stays a bare token.
        connect(combo, &QComboBox::currentTextChanged, this, [commitSet, combo](const QString&) {
            commitSet(combo->currentText());
        });
        lay->addWidget(combo, 1);
        break;
    }
    case Kind::Int:
    case Kind::Double:
    {
        const double current = initial.toDouble();
        if (kind == Kind::Int)
        {
            QSpinBox* box = new QSpinBox(row);
            box->setRange(-2147483647, 2147483647);
            box->setButtonSymbols(QAbstractSpinBox::NoButtons);
            box->setValue(static_cast<int>(current));
            connect(box, &QSpinBox::editingFinished, this, [box, commitSet]() {
                commitSet(QString::number(box->value()));
            });
            lay->addWidget(box, 1);
        }
        else
        {
            QDoubleSpinBox* box = new QDoubleSpinBox(row);
            box->setRange(-1e15, 1e15);
            box->setDecimals(6);
            box->setButtonSymbols(QAbstractSpinBox::NoButtons);
            box->setValue(current);
            connect(box, &QDoubleSpinBox::editingFinished, this, [box, commitSet]() {
                commitSet(QString::number(box->value(), 'g', 9));
            });
            lay->addWidget(box, 1);
        }
        break;
    }
    case Kind::Tuple:
    {
        QStringList parts;
        splitTuple(initial, parts);
        const bool integral = entry.typeName.find("int") != std::string::npos;
        QWidget* group = new QWidget(row);
        QHBoxLayout* groupLay = new QHBoxLayout(group);
        groupLay->setContentsMargins(0, 0, 0, 0);
        groupLay->setSpacing(2);
        // Short component captions; color3f/4f read as RGBA like the reference.
        static const char* colorCaps[] = { "R", "G", "B", "A" };
        static const char* vecCaps[] = { "X", "Y", "Z", "W" };
        const bool colorType = entry.typeName.find("color") != std::string::npos;
        std::vector<QAbstractSpinBox*> boxes;
        for (int i = 0; i < parts.size(); ++i)
        {
            const char* caption = (i < 4) ? (colorType ? colorCaps[i] : vecCaps[i]) : "";
            QLabel* cap = new QLabel(QString::fromLatin1(caption), group);
            cap->setStyleSheet(colorType ? QStringLiteral("color: %1; font-weight: bold;")
                    .arg(QString::fromLatin1(i == 0 ? "#e06c75" : i == 1 ? "#98c379"
                                                      : i == 2 ? "#61afef" : "#c678dd"))
                                        : QStringLiteral("color: palette(mid);"));
            groupLay->addWidget(cap);
            QAbstractSpinBox* box = nullptr;
            if (integral)
            {
                QSpinBox* s = new QSpinBox(group);
                s->setRange(-2147483647, 2147483647);
                s->setValue(parts[i].trimmed().toInt());
                box = s;
            }
            else
            {
                QDoubleSpinBox* s = new QDoubleSpinBox(group);
                s->setRange(-1e15, 1e15);
                s->setDecimals(6);
                s->setValue(parts[i].trimmed().toDouble());
                box = s;
            }
            box->setButtonSymbols(QAbstractSpinBox::NoButtons);
            groupLay->addWidget(box, 1);
            boxes.push_back(box);
        }
        auto commitTuple = [this, pathText, name, typeName, boxes]() {
            QStringList values;
            for (QAbstractSpinBox* b : boxes)
            {
                if (auto* s = qobject_cast<QSpinBox*>(b))
                    values << QString::number(s->value());
                else
                    values << QString::number(qobject_cast<QDoubleSpinBox*>(b)->value(), 'g', 9);
            }
            Q_EMIT attrSetRequested(pathText, name,
                '(' + values.join(QStringLiteral(", ")) + ')', typeName);
        };
        for (QAbstractSpinBox* b : boxes)
            connect(b, &QAbstractSpinBox::editingFinished, this, commitTuple);
        lay->addWidget(group, 1);
        break;
    }
    case Kind::String:
    {
        QLineEdit* edit = new QLineEdit(unquoteStringLiteral(initial), row);
        connect(edit, &QLineEdit::editingFinished, this, [edit, commitSet]() {
            commitSet(quoteStringLiteral(edit->text()));
        });
        lay->addWidget(edit, 1);
        break;
    }
    case Kind::Token:
    case Kind::Text:
    {
        // Raw CLI text (tokens, arrays, matrices, ...). The text is validated
        // by the real parser before it is committed; a bad literal turns the
        // field red instead of firing a command.
        QLineEdit* edit = new QLineEdit(initial, row);
        if (initial.isEmpty())
            edit->setPlaceholderText(QStringLiteral("(no value - type a literal)"));
        else if (kind == Kind::Token)
            edit->setText(unquoteStringLiteral(initial));
        connect(edit, &QLineEdit::editingFinished, this, [edit, commitSet, entry]() {
            const QString text = (entry.typeName == "token" || entry.typeName == "uniform token")
                ? unquoteStringLiteral(edit->text())
                : edit->text();
            if (text == QString::fromStdString(entry.authored ? entry.valueText : entry.defaultText))
                return; // nothing changed (focus loss alone must not commit)
            try
            {
                UsdStudio::Cli::parseTypedValue(entry.typeName, text.toStdString());
                edit->setStyleSheet(QString());
            }
            catch (const std::exception&)
            {
                edit->setStyleSheet(QStringLiteral(
                    "QLineEdit { border: 1px solid palette(red); }"));
                return;
            }
            commitSet(text);
        });
        lay->addWidget(edit, 1);
        break;
    }
    }

    return row;
}

void PropertyDock::promptAddAttribute()
{
    if (path_.IsEmpty() || !stage_ || !stage_->GetPrimAtPath(path_))
        return;

    bool ok = false;
    QString name = QInputDialog::getText(this, QStringLiteral("Add Attribute"),
        QStringLiteral("Attribute name (custom ones start with 'custom:'):"),
        QLineEdit::Normal, QStringLiteral("custom:"), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;

    QStringList typeItems;
    for (const std::string& type : UsdStudio::Cli::supportedValueTypes())
        typeItems << QString::fromStdString(type);
    QString type = QInputDialog::getItem(this, QStringLiteral("Add Attribute"),
        QStringLiteral("Value type:"), typeItems, 0, false, &ok);
    if (!ok || type.isEmpty())
        return;

    QString value = QInputDialog::getText(this, QStringLiteral("Add Attribute"),
        QStringLiteral("Initial value (%1):").arg(type), QLineEdit::Normal,
        defaultLiteralFor(type), &ok);
    if (!ok)
        return;

    try
    {
        UsdStudio::Cli::parseTypedValue(type.toStdString(), value.toStdString());
    }
    catch (const std::exception& e)
    {
        QMessageBox::warning(this, QStringLiteral("Add Attribute"),
            QStringLiteral("The value does not parse as %1:\n%2").arg(type, e.what()));
        return;
    }

    Q_EMIT attrSetRequested(QString::fromStdString(path_.GetAsString()), name, value, type);
}

QString PropertyDock::promptAssetPath(const QString& title)
{
    if (!stage_ || path_.IsEmpty())
        return {};
    QString file = QFileDialog::getOpenFileName(this, title, QString(),
        QStringLiteral("USD files (*.usd *.usda *.usdc *.usdz);;All files (*)"));
    if (file.isEmpty())
        return {};
    // Stage-relative asset paths always use '/'; Qt hands us native '\'.
    file.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return file;
}

void PropertyDock::updateAddMenuState()
{
    const bool hasPrim = stage_ && !path_.IsEmpty() && stage_->GetPrimAtPath(path_);
    for (QAction* action : { actAttribute_, actReference_, actPayload_, actStage_, actXform_ })
    {
        if (action)
            action->setEnabled(hasPrim);
    }
}
