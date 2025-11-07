/*
 * Copyright (c) 2017-2025 The Forge Interactive Inc.
 *
 * This file is part of The-Forge
 * (see https://github.com/ConfettiFX/The-Forge).
 *
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 */

#ifndef IUI_H
#define IUI_H

#include "../../Application/Config.h"

// SCRIPTED TESTING :
// For now, if a script file with the name "Test.lua", exist in the script directory, will run once an execution.
// Lua function name resolution:
// - UI Widget "label"s will be included in the name
//		- For Widget events: label name + "Event Name". e.g., Lua Function name for label - "Press", event - OnEdited : "PressOnEdited"
//		- For Widget modifier ints/floats: "Set" and "Get" function set will be added as a prefix to label name.
//											e.g., "X" variable will have "SetX" and "GetX" pair of functions
// To add global Lua functions, independent of Unit Tests, add definition in UIApp::Init (Check LOGINFO there for example).

#include "../../Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"
#include "../../Utilities/ThirdParty/OpenSource/bstrlib/bstrlib.h"

#include "../../Utilities/Interfaces/IMath.h"
#include "../../Utilities/Interfaces/INodeGraph.h"
#include "../../Utilities/Reflection/Serialization.h"

typedef struct Renderer       Renderer;
typedef struct Cmd            Cmd;
typedef struct RenderTarget   RenderTarget;
typedef struct SwapChain      SwapChain;
typedef struct PipelineCache  PipelineCache;
typedef struct TypeInfoStruct TypeInfoStruct;
typedef struct Texture        Texture;

#define MAX_LABEL_STR_LENGTH              128
#define MAX_FORMAT_STR_LENGTH             30
#define MAX_TITLE_STR_LENGTH              128
#define COMPACT_UI_LABEL_WIDTH_PERCENTAGE 40
#define COMPACT_UI_SLIDER_CURSOR_SIZE     5.0f
#define DEFAULT_ROW_HEIGHT                25.0f
/****************************************************************************/
// MARK: - Forge UI Widget API
/****************************************************************************/
typedef struct UIWidget UIWidget;
typedef void*           UIWindowHandle;

enum UIWidgetType
{
    WIDGET_TYPE_NONE,
    WIDGET_TYPE_COLLAPSING_HEADER,
    WIDGET_TYPE_COLLAPSING_SELECTABLE_HEADER,
    WIDGET_TYPE_SELECTABLE_LABEL,
    WIDGET_TYPE_DEBUG_TEXTURES,
    WIDGET_TYPE_LABEL,
    WIDGET_TYPE_COLOR_LABEL,
    WIDGET_TYPE_SEPARATOR,
    WIDGET_TYPE_VERTICAL_SEPARATOR,
    WIDGET_TYPE_BUTTON,
    WIDGET_TYPE_BUTTON_IMAGE,
    WIDGET_TYPE_SLIDER_FLOAT,
    WIDGET_TYPE_SLIDER_FLOAT2,
    WIDGET_TYPE_SLIDER_FLOAT3,
    WIDGET_TYPE_SLIDER_FLOAT4,
    WIDGET_TYPE_PROPERTY_INT,
    WIDGET_TYPE_SLIDER_INT,
    WIDGET_TYPE_SLIDER_UINT,
    WIDGET_TYPE_RADIO_BUTTON,
    WIDGET_TYPE_CHECKBOX,
    WIDGET_TYPE_CHECKBOX_IMAGE,
    WIDGET_TYPE_DROPDOWN,
    WIDGET_TYPE_COLUMN,
    WIDGET_TYPE_PROGRESS_BAR,
    WIDGET_TYPE_COLOR_RGBA8_SLIDER,
    WIDGET_TYPE_COLOR_RGBA32_SLIDER,
    WIDGET_TYPE_GRADIENT_RGB32,
    WIDGET_TYPE_GRADIENT_RGBA32,
    WIDGET_TYPE_HISTOGRAM,
    WIDGET_TYPE_PLOT_LINES,
    WIDGET_TYPE_COLOR_PICKER,
    WIDGET_TYPE_COLOR3_PICKER,
    WIDGET_TYPE_COLOR_BUTTON,
    WIDGET_TYPE_COLOR3_BUTTON,
    WIDGET_TYPE_TEXTBOX,
    WIDGET_TYPE_DYNAMIC_TEXT,
    WIDGET_TYPE_FILLED_RECT,
    WIDGET_TYPE_TOOLTIP,
    WIDGET_TYPE_LINE,
    WIDGET_TYPE_CURVE,
    WIDGET_TYPE_CUSTOM_CHART
};

enum UIWidgetState
{
    WIDGET_STATE_MODIFIED = 1 << 1,
    WIDGET_STATE_INACTIVE = 1 << 2,                                       // widget is neither active nor hovered
    WIDGET_STATE_ENTERED = 1 << 3,                                        // widget has been hovered on the current frame
    WIDGET_STATE_HOVER = 1 << 4,                                          // widget is being hovered
    WIDGET_STATE_ACTIVATED = 1 << 5,                                      // widget is currently activated
    WIDGET_STATE_LEFT = 1 << 6,                                           // widget is not hovered anymore
    WIDGET_STATE_HOVERED = WIDGET_STATE_HOVER | WIDGET_STATE_MODIFIED,    // widget is being hovered
    WIDGET_STATE_ACTIVE = WIDGET_STATE_ACTIVATED | WIDGET_STATE_MODIFIED, // widget is currently activated
};

enum UIStyleColor
{
    UI_COLOR_TEXT,
    UI_COLOR_SELECT_NORMAL,
    UI_COLOR_SELECT_HOVER,
    UI_COLOR_SELECT_PRESSED,
    UI_COLOR_SELECT_NORMAL_ACTIVE,
    UI_COLOR_SELECT_HOVER_ACTIVE,
    UI_COLOR_SELECT_PRESSED_ACTIVE,
    UI_COLOR_COUNT
};

enum UISymbolType
{
    UI_SYMBOL_NONE,
    UI_SYMBOL_X,
    UI_SYMBOL_UNDERSCORE,
    UI_SYMBOL_CIRCLE_SOLID,
    UI_SYMBOL_CIRCLE_OUTLINE,
    UI_SYMBOL_RECT_SOLID,
    UI_SYMBOL_RECT_OUTLINE,
    UI_SYMBOL_TRIANGLE_UP,
    UI_SYMBOL_TRIANGLE_DOWN,
    UI_SYMBOL_TRIANGLE_LEFT,
    UI_SYMBOL_TRIANGLE_RIGHT,
    UI_SYMBOL_PLUS,
    UI_SYMBOL_MINUS,
    UI_SYMBOL_TRIANGLE_UP_OUTLINE,
    UI_SYMBOL_TRIANGLE_DOWN_OUTLINE,
    UI_SYMBOL_TRIANGLE_LEFT_OUTLINE,
    UI_SYMBOL_TRIANGLE_RIGHT_OUTLINE,
    UI_SYMBOL_MAX
};

typedef uint32_t UIWidgetId;

typedef enum UIWidgetEditFilter
{
    WIDGET_EDIT_FILTER_NONE = 0,
    WIDGET_EDIT_FILTER_ASCII,
    WIDGET_EDIT_FILTER_FLOAT,
    WIDGET_EDIT_FILTER_DECIMAL,
    WIDGET_EDIT_FILTER_HEX,
    WIDGET_EDIT_FILTER_OCT,
    WIDGET_EDIT_FILTER_BINARY
} UIWidgetEditFilter;

typedef enum UIWidgetEditEvent
{
    WIDGET_EDIT_EVENT_ACTIVE = 0,  // edit widget is currently being modified
    WIDGET_EDIT_EVENT_INACTIVE,    // edit widget is not active and is not being modified
    WIDGET_EDIT_EVENT_ACTIVATED,   // edit widget went from state inactive to state active
    WIDGET_EDIT_EVENT_DEACTIVATED, // edit widget went from state active to state inactive
    WIDGET_EDIT_EVENT_COMMITED     // edit widget has recieved an enter and lost focus
} UIWidgetEditEvent;
typedef uint32_t UIWidgetEditEvents;

typedef enum UIWidgetChartEvent
{
    WIDGET_CHART_EVENT_HOVERED = 1 << 0,
    WIDGET_CHART_EVENT_CLICKED = 1 << 1
} UIWidgetChartEvent;
typedef uint32_t UIWidgetChartEvents;

typedef enum UIWidgetInteractionType
{
    WIDGET_INTERACTION_UNUSED,
    WIDGET_INTERACTION_VISIBLE,
    WIDGET_INTERACTION_CHANGED,
    WIDGET_INTERACTION_PRESSED,
    WIDGET_INTERACTION_SELECTED,
    WIDGET_INTERACTION_EDIT_EVENTS,
    WIDGET_INTERACTION_CHART_EVENTS
} UIWidgetInteractionType;

typedef struct UIWidgetInteraction
{
    UIWidgetId              id;
    UIWidgetInteractionType type;
    union
    {
        bool                visible;
        bool                changed;
        bool                pressed;
        int                 selected;
        UIWidgetEditEvents  editEvents;
        UIWidgetChartEvents chartEvents;
    };
} UIWidgetInteraction;

typedef void (*UICallback)(void* pUserData);

typedef enum UIContextMenuItemType
{
    UI_CONTEXT_MENU_ITEM = 0,
    UI_CONTEXT_MENU_TAB = 1,
} UIContextMenuItemType;

typedef struct UIContextMenuItem
{
    const char*           pName;
    UIContextMenuItemType mType;
    union
    {
        struct
        {
            UICallback pOnSelect;
            void*      pOnSelectUserData;
        } mItemData;

        struct
        {
            uint32_t           mMemberCount;
            UIContextMenuItem* pMembers;
        } mTabData;
    };

} UIContextMenuItem;

#ifndef MAX_GRADIENT_KEYFRAME_COUNT
#define MAX_GRADIENT_KEYFRAME_COUNT 16
#endif

typedef struct GradientType
{
    float4   mKeyColors[MAX_GRADIENT_KEYFRAME_COUNT];
    float    mKeyValues[MAX_GRADIENT_KEYFRAME_COUNT];
    uint32_t mAllocatedKeyCount;
    int32_t  mSelectedKeyIdx;
} GradientType;

typedef struct UIGradientColor
{
    float4*   pKeyColors;
    float*    pKeyValues;
    uint32_t* pAllocatedKeyCount;
    int32_t*  pSelectedKeyIdx;
    uint32_t  mMaxKeyCount;
    float     mStartKeyValue;
    float     mEndKeyValue;
    bool      mFixedEndings;
} UIGradientColor;

typedef enum UIMessageBoxButton:
    uint32_t
{
    UI_MESSAGE_BOX_BUTTON_OK = 1,
    UI_MESSAGE_BOX_BUTTON_YES = 2,
    UI_MESSAGE_BOX_BUTTON_NO = 4,
    UI_MESSAGE_BOX_BUTTON_CLOSE = 8,

    UI_MESSAGE_BOX_BUTTON_OK_IDX = 0,
    UI_MESSAGE_BOX_BUTTON_YES_IDX = 1,
    UI_MESSAGE_BOX_BUTTON_NO_IDX = 2,
    UI_MESSAGE_BOX_BUTTON_CLOSE_IDX = 3,

    UI_MESSAGE_BOX_BUTTON_COUNT = 4
} UIMessageBoxButton;

typedef void (*MessageBoxCallback)(void* pUserData);

typedef struct UIMessageBoxInfo
{
    MessageBoxCallback mCallbacks[UI_MESSAGE_BOX_BUTTON_COUNT];
    void*              pUserDatas[UI_MESSAGE_BOX_BUTTON_COUNT];

    const char* pTitle;
    const char* pText;
    uint32_t    mFlags;
} UIMessageBoxInfo;

typedef struct UINodeGraphEditor UINodeGraphEditor;

typedef struct NodeDataUI
{
    float  mInputPortsNameOffset[NODE_GRAPH_PORT_MAX];
    float2 mSize;
    float  mInputPortStep;
    float  mOutputPortStep;
    float  mPortHeight;
} NodeDataUI;

typedef UIWidgetInteraction (*UIDrawCustomNodeCallback)(NGNode* pNode, NodeDataUI uiData);

typedef struct UINodeCustomWidgets
{
    float2                   mRectSize;
    UIDrawCustomNodeCallback pDrawCustomNode;
} UINodeCustomWidgets;

typedef enum UINodeDescFlags
{
    UI_NODE_DESC_FLAG_NONE = 0,
    UI_NODE_DESC_FLAG_NO_REMOVABLE = 1,
    UI_NODE_DESC_FLAG_HIDDEN_CONTEXT_ITEM = 2,

    // only when custom ui is used for node
    UI_NODE_DESC_FLAG_DRAW_PORT_REFLECTED = 4,
    UI_NODE_DESC_FLAG_DRAW_OTHER_REFLECTION = 8,
} UINodeDescFlags;

/// Macros for more concise definition of UI code with result type checking.
/// "interaction" should be the full call to one of the widget functions that return UIWidgetInteraction.
/// example: if ( UI_WIDGET_IS_PRESSED( uiButton( label ) ) ) { ... }
FORGE_API UIWidgetInteraction uiWidgetAssertType(UIWidgetInteraction result, UIWidgetInteractionType type);
#define UI_WIDGET_IS_VISIBLE(interaction)      uiWidgetAssertType(interaction, WIDGET_INTERACTION_VISIBLE).visible == true
#define UI_WIDGET_IS_CHANGED(interaction)      uiWidgetAssertType(interaction, WIDGET_INTERACTION_CHANGED).changed == true
#define UI_WIDGET_IS_PRESSED(interaction)      uiWidgetAssertType(interaction, WIDGET_INTERACTION_PRESSED).pressed == true
#define UI_WIDGET_GET_SELECTED(interaction)    uiWidgetAssertType(interaction, WIDGET_INTERACTION_SELECTED).selected
#define UI_WIDGET_GET_EDIT_EVENTS(interaction) uiWidgetAssertType(interaction, WIDGET_INTERACTION_EDIT_EVENTS).editEvents
#define UI_WIDGET_IS_CHART_POINT_CLICKED(interaction) \
    uiWidgetAssertType(interaction, WIDGET_INTERACTION_CHART_EVENTS).chartEvents& WIDGET_CHART_EVENT_CLICKED
#define UI_WIDGET_IS_CHART_POINT_HOVERED(interaction) \
    uiWidgetAssertType(interaction, WIDGET_INTERACTION_CHART_EVENTS).chartEvents& WIDGET_CHART_EVENT_HOVERED

// Widgets: Text
typedef enum UIAlignmentText
{
    ALIGN_LEFT,
    ALIGN_CENTER,
    ALIGN_RIGHT,
    ALIGN_WRAPPED
} UIAlignmentText;
typedef enum UITextMode
{
    TEXT_MODE_ALIGNED,
    TEXT_MODE_WRAPPED
} UITextMode;

void uiText(const bstring* text, UIAlignmentText alignment);

// Widgets: Main
// Disable unused return value PVS warnings, since using UIWidgetInteraction is optional
//-V::1071
FORGE_API UIWidgetInteraction uiCollapsingHeaderBegin(const char* label, bool initCollapsed);
FORGE_API UIWidgetInteraction uiCollapsingHeaderSelectedBegin(const char* label, bool initCollapsed, bool* selected);
FORGE_API UIWidgetInteraction uiCollapsingHeaderBeginWithState(const char* label, bool* expanded);
FORGE_API UIWidgetInteraction uiCollapsingHeaderSelectedBeginWithState(const char* label, bool* expanded, bool* selected);

FORGE_API void                uiCollapsingHeaderEnd();
FORGE_API UIWidgetInteraction uiSelectableLabelBegin(const char* label, bool* selected);
FORGE_API UIWidgetInteraction uiDebugTexture(const Texture* handle, float2 textureDisplaySize);
FORGE_API UIWidgetInteraction uiLabel(const char* label, UIAlignmentText alignment);
FORGE_API UIWidgetInteraction uiColorLabel(const char* label, UIAlignmentText alignment, float4 color);
FORGE_API UIWidgetInteraction uiSeparator(float4 color, float thickness);
FORGE_API UIWidgetInteraction uiVerticalSeparator(float4 color, float thickness);
FORGE_API UIWidgetInteraction uiSeparatorStyled(float thickness);
FORGE_API UIWidgetInteraction uiVerticalSeparatorStyled(float thickness);
FORGE_API UIWidgetInteraction uiButton(const char* label);
FORGE_API UIWidgetInteraction uiButtonImage(const char* label, const Texture* handle, uint2 size, uint4 rect);
FORGE_API UIWidgetInteraction uiButtonSymbol(UISymbolType type);
FORGE_API UIWidgetInteraction uiSliderCursorFloat(float* val, float min, float max, float step);
FORGE_API UIWidgetInteraction uiSliderFloat(float* val, float min, float max, float step);
FORGE_API UIWidgetInteraction uiSliderFloat2(float2* val, float2 min, float2 max, float2 step);
FORGE_API UIWidgetInteraction uiSliderFloat3(float3* val, float3 min, float3 max, float3 step);
FORGE_API UIWidgetInteraction uiSliderFloat4(float4* val, float4 min, float4 max, float4 step);
FORGE_API UIWidgetInteraction uiPropertyInt(int32_t* val, int32_t min, int32_t max, int32_t step);
FORGE_API UIWidgetInteraction uiSliderInt(int32_t* val, int32_t min, int32_t max, int32_t step);
FORGE_API UIWidgetInteraction uiSliderUint(uint32_t* val, uint32_t min, uint32_t max, uint32_t step);
FORGE_API UIWidgetInteraction uiRadioButton(const char* label, bool* active);
FORGE_API UIWidgetInteraction uiCheckbox(const char* label, bool* active);
FORGE_API UIWidgetInteraction uiCheckboxImage(const Texture* handle, uint2 size, uint4 rect, bool* active);
FORGE_API UIWidgetInteraction uiDropdown(const char* const* items, int count, int selected);
FORGE_API UIWidgetInteraction uiColumnBegin(const char* label, bool showLabel);
FORGE_API void                uiColumnEnd();
FORGE_API UIWidgetInteraction uiProgressBar(size_t* current, size_t max, bool modifyable);
FORGE_API UIWidgetInteraction uiColorSliderRGBA8(uint32_t* color);
FORGE_API UIWidgetInteraction uiColorSliderRGBA32(float4* color);
FORGE_API UIWidgetInteraction uiHistogram(float start, float end, float binInterval, const float* values, size_t count);
FORGE_API UIWidgetInteraction uiPlotLines(const float* values, size_t count, float minValue, float maxValue, bool showPoints);
FORGE_API UIWidgetInteraction uiColorPicker(float4* color);
FORGE_API UIWidgetInteraction uiColor3Picker(float3* color);
FORGE_API UIWidgetInteraction uiColorButton(float4* color);
FORGE_API UIWidgetInteraction uiColor3Button(float3* color);
FORGE_API UIWidgetInteraction uiGradientColor3Button(UIGradientColor* gradientData);
FORGE_API UIWidgetInteraction uiGradientColor4Button(UIGradientColor* gradientData);
FORGE_API float4              uiGetGradientColor(UIGradientColor* gradientData, float value);
FORGE_API void                uiSortGradient(UIGradientColor* gradientData);
FORGE_API UIWidgetInteraction uiTextbox(const char* label, bstring* text, UIWidgetEditFilter textFilter);
FORGE_API UIWidgetInteraction uiDynamicText(bstring* text, float4 rgbaColor, UITextMode mode, UIAlignmentText alignment);
FORGE_API UIWidgetInteraction uiFilledRect(float4 rgbaColor, float rounding);
FORGE_API UIWidgetInteraction uiTooltipText(const char* text);
FORGE_API UIWidgetInteraction uiTooltipBegin(float tooltipWidth);
FORGE_API void                uiTooltipEnd();
FORGE_API UIWidgetInteraction uiLine(vec2 p0, vec2 p1, float thickness, float4 rgbaColor);
FORGE_API UIWidgetInteraction uiCurve(vec2 p0, vec2 ctrl0, vec2 ctrl1, vec2 p1, float thickness, float4 rgbaColor);
FORGE_API void                uiSpacer(uint32_t widgetCount = 1);
FORGE_API bool                uiIsOpenContextMenu();
FORGE_API bool                uiAddContextMenu(UIContextMenuItem* pItems, uint32_t countItems, float2 size, bool useScrollbar);
FORGE_API bool                uiRemoveContextMenu();
FORGE_API void                uiUpdateContextMenu();
FORGE_API void                uiMessageBox(const UIMessageBoxInfo* pInfo);
FORGE_API void                uiWinSpacer(uint32_t widgetCount = 1);

/****************************************************************************/
// MARK: - Node Graph Editor
/****************************************************************************/

FORGE_API UINodeGraphEditor*  uiAddNodeGraphEditor(NodeGraphContext* pNodeGraphCtx);
FORGE_API UIWidgetInteraction uiNodeGraphEditor(UINodeGraphEditor* pEditor);
FORGE_API void                uiDrawEmptyNodeGraphEditor();
FORGE_API void                uiSetPortTypeColor(UINodeGraphEditor* pEditor, float3 color, int32_t portType);
FORGE_API void                uiSetDrawCustomNode(UINodeGraphEditor* pEditor, const UINodeCustomWidgets* pDrawCustomNode, int32_t nodeType);
FORGE_API void                uiSetNodeDescFlag(UINodeGraphEditor* pEditor, int32_t nodeType, UINodeDescFlags flag, bool enable);
FORGE_API void                uiRemoveNodeGraphEditor(UINodeGraphEditor* pEditor);

typedef enum UIChartType
{
    UI_CHART_LINES,
    UI_CHART_COLUMN
} UIChartType;
FORGE_API UIWidgetInteraction uiChartBegin(UIChartType type, int numPoints, float min, float max);
FORGE_API UIWidgetInteraction uiChartBeginColored(UIChartType type, float4 color, float4 pointHighlight, int numPoints, float min,
                                                  float max);
// Widgets from uiChartPush are not tracked, so do not use the returned id.
// To query the state of the point use UI_WIDGET_IS_CHART_POINT_### macro.
FORGE_API UIWidgetInteraction uiChartPush(float val);
FORGE_API void                uiChartEnd();
// Set colors of the next chart points. Useful when unique points may have different colors.
FORGE_API void                uiChartSetColor(float4 color, float4 pointHighlight);
FORGE_API void                uiChartResetColor();

// Widget utilities
// query state of a specific widget by id
FORGE_API bool uiIsWidgetHovered(UIWidgetId id);
FORGE_API bool uiIsWidgetActive(UIWidgetId id);
FORGE_API bool uiIsWidgetFocused(UIWidgetId id);
FORGE_API bool uiIsWidgetClicked(UIWidgetId id);
FORGE_API bool uiIsWidgetVisible(UIWidgetId id);
FORGE_API bool uiIsWidgetEdited(UIWidgetId id);
FORGE_API bool uiIsWidgetActivated(UIWidgetId id);
FORGE_API bool uiIsWidgetDeactivated(UIWidgetId id);
FORGE_API bool uiIsWidgetDeactivatedAfterEdit(UIWidgetId id);

// Gets id of the last processed widget
FORGE_API UIWidgetId uiGetWidgetId();
FORGE_API UIWidget* uiGetWidgetById(UIWidgetId id);

FORGE_API bool uiIsNextWidgetHovered();
FORGE_API bool uiIsNextWidgetActive();
FORGE_API bool uiIsNextWidgetFocused();
FORGE_API bool uiIsNextWidgetClicked();
FORGE_API bool uiIsNextWidgetVisible();
FORGE_API bool uiIsNextWidgetEdited();
FORGE_API bool uiIsNextWidgetActivated();
FORGE_API bool uiIsNextWidgetDeactivated();
FORGE_API bool uiIsNextWidgetDeactivatedAfterEdit();

// UI windows
// Act as the canvas and main persistent state
typedef uint32_t UIWindowId;
typedef uint32_t UIWindowFlags;

typedef struct UIWindowDesc
{
    const char*   pWindowTitle;
    vec2          mStartPos;
    vec2          mStartSize;
    UIWindowFlags mFlags;
} UIWindowDesc;

enum UIWindowFlag
{
    UI_WINDOW_BORDER = 1 << 0,
    UI_WINDOW_MOVABLE = 1 << 1,
    UI_WINDOW_SCALABLE = 1 << 2,
    UI_WINDOW_CLOSABLE = 1 << 3,
    UI_WINDOW_MINIMIZABLE = 1 << 4,
    UI_WINDOW_NO_SCROLLBAR = 1 << 5,
    UI_WINDOW_TITLE = 1 << 6,
    UI_WINDOW_SCROLL_AUTO_HIDE = 1 << 7,
    UI_WINDOW_BACKGROUND = 1 << 8,
    UI_WINDOW_SCALE_LEFT = 1 << 9,
    UI_WINDOW_NO_INPUT = 1 << 10,
    UI_WINDOW_INIT_MINIMIZED = 1 << 15,
    UI_WINDOW_INIT_HEIGHT_FIT = 1 << 17
};

typedef enum UIPanelType
{
    UI_PANEL_WINDOW,
    UI_PANEL_GROUP,
    UI_PANEL_MENU
    // UI_PANEL_POPUP
} UIPanelType;

typedef struct UIWindowInteraction
{
    UIWindowId  id;
    UIPanelType panelType;
    bool        fillable;
} UIWindowInteraction;

FORGE_API bool uiPanelAssertTypeGetFillable(UIWindowInteraction result, UIPanelType type);
#define UI_WINDOW_IS_VISIBLE(interaction) uiPanelAssertTypeGetFillable(interaction, UI_PANEL_WINDOW) == true
#define UI_GROUP_IS_VISIBLE(interaction)  uiPanelAssertTypeGetFillable(interaction, UI_PANEL_GROUP) == true

FORGE_API UIWindowInteraction uiBeginWidgetWindow(const UIWindowDesc* pDesc);
FORGE_API void                uiEndWidgetWindow();

// Widget groups
// Act as sub-windows used for complex widget layouting
FORGE_API UIWindowInteraction uiBeginWidgetGroup(const char* title, UIWindowFlags flags);
FORGE_API void                uiEndWidgetGroup();

// Menu bar
FORGE_API void                uiBeginMenuBar();
FORGE_API UIWidgetInteraction uiBeginMenuBarLabel(const char* title, uint32_t labelWidth, uint32_t dropdownWidth);
FORGE_API UIWidgetInteraction uiMenuBarItem(const char* title);
FORGE_API UIWidgetInteraction uiButtonMenuBarLabel(const char* title, uint32_t labelWidth);
FORGE_API void                uiEndMenuBarLabel();
FORGE_API void                uiEndMenuBar();

// Tab bar
FORGE_API void                uiBeginTabBar(uint32_t maxTabsInRow);
FORGE_API UIWidgetInteraction uiTab(const char* title, uint32_t labelWidth, int32_t* pSelectedTab, bool* pActive);
FORGE_API void                uiEndTabBar();

//
// Window utilities
FORGE_API UIWindowHandle uiFindWindowByTitle(const char* title);
FORGE_API UIWindowHandle uiGetCurrentWindow();

// Widget disabe
FORGE_API void uiBeginWidgetDisable();
FORGE_API void uiEndWidgetDisable();

// queries for last window widget in the stack
// maybe we can get away with using uiIsWidget### functions for windows, although both Imgui and Nuklear differentiate between them
// FORGE_API bool uiIsWindowHidden();
// FORGE_API bool uiIsWindowCollapsed();
// FORGE_API bool uiIsWindowFocused();
// FORGE_API bool uiIsWindowHovered();

FORGE_API vec2 uiGetWindowPos();
FORGE_API vec2 uiGetWindowSize();
FORGE_API vec2 uiGetWindowWidth();
FORGE_API vec2 uiGetWindowHeight();

// setting functions for last window widget, e.g. ...
FORGE_API void uiSetWindowPos(vec2 pos);
FORGE_API void uiSetWindowSize(vec2 pos);
FORGE_API void uiSetWindowCollapsed(bool collapsed);
FORGE_API void uiSetWindowFocus();

FORGE_API void uiPushWindowBackgroundColor(float4 color);
FORGE_API void uiPopWindowBackgroundColor();
FORGE_API void uiPushWindowTransparency(float alpha);
FORGE_API void uiPopWindowTransparency();

FORGE_API void uiUpdateWindowVisibilityByTitle(const char* title, bool visible);
FORGE_API void uiUpdateWindowVisibilityByHandle(UIWindowHandle handle, bool visible);

typedef struct WidgetData
{
    TypeInfoStructMember* pMember;
    UIWidgetType          mType;
    bool                  mActive;
    bool                  mChanged;

    // additional data
    union
    {
        // collapsed header
        struct
        {
            bool     mIsCollapsed;
            uint32_t internalWidgetsCount;
        };
    };
} WidgetData;

typedef struct ReflectedWidgetData
{
    WidgetData* pWidgets;
    uint32_t    mWidgetCount;
    uint32_t    mInternalDepth;
    uint32_t    mInternalCurrWidgetIndex;
} ReflectedWidgetData;

/****************************************************************************/
// MARK: - Layout Manipulation API
/****************************************************************************/

enum UILayoutFormat
{
    // provided sizes and positions will be..
    LAYOUT_DYNAMIC = 0, // in ratios [0.0f, 1.0f]
    LAYOUT_STATIC       // in static pixels
};

// begins a new layout space that allows to specify each widget's position and size with uiLayoutSpacePush
FORGE_API void uiLayoutSpaceBegin(UILayoutFormat format, float rowHeight, int widgetCount);
// specifies position and size for the next widget in its own relative coordinate space
FORGE_API void uiLayoutSpacePush(vec2 pos, vec2 size);
// ends layout space
FORGE_API void uiLayoutSpaceEnd();

// Less flexible version than uiLayoutSpace, but is more concise. Allows to specify widget widths within a row.
// Supports auto repeat.
FORGE_API void  uiLayoutRow(UILayoutFormat format, float rowHeight, int widgetCount, const float* widgetWidths);
FORGE_API void  uiLayoutRowBegin(UILayoutFormat format, float rowHeight, int widgetCount);
FORGE_API void  uiLayoutRowPush(float ratioOrWidth);
FORGE_API void  uiLayoutRowEnd();
FORGE_API float uiGetDefaultRowHeight();
FORGE_API float uiGetDefaultRowPadding();

// Automatically layouts a provided number of widgets within a row. Supports auto repeat.
FORGE_API void uiLayoutAutoRows(int colsPerRow);
FORGE_API void uiLayoutAutoTextRows(int colsPerRow);
FORGE_API void uiLayoutDynamicRows(float rowHeight, int colsPerRow);
FORGE_API void uiLayoutDynamicTextRows(float rowHeight, int colsPerRow);
FORGE_API void uiLayoutSetMinRowHeight(float minHeight);
FORGE_API void uiLayoutHorizontalSpace(int cols);

// helper functions
// float4 bounds - (x, y, w, h)
FORGE_API vec2   uiLayoutGetTextSize(const char* text, int textLength);
FORGE_API float  uiLayoutGetFontHeight();
FORGE_API vec2   uiLayoutGetPadding();
// call after uiLayoutSpaceBegin. Calculates total allocated space for the current layout space
FORGE_API float4 uiLayoutSpaceBounds();
// convert position from layout space coord space to screen space
FORGE_API vec2   uiLayoutSpaceSpaceToScreen(vec2 pos);
// convert position from screen space to layout space coord space
FORGE_API vec2   uiLayoutSpaceSpaceToLocal(vec2 pos);
// convert rectangle from layout space coord space to screen space
FORGE_API float4 uiLayoutSpaceSpaceRectToScreen(float4 bounds);
// convert rectangle from screen space to layout space coord space
FORGE_API float4 uiLayoutSpaceSpaceRectToLocal(float4 bounds);

/****************************************************************************/
// MARK: - Style
/****************************************************************************/

FORGE_API void uiPushStyleColor(UIStyleColor style, float4 color);
FORGE_API void uiPopStyleColor();

/****************************************************************************/
// MARK: - Font API
/****************************************************************************/

typedef uintptr_t UIFontHandle;

// not sure if we are using font atlases, if yes we could use indices into the atlas instead of pointers.
// pushing font makes subsequently touched widgets use it until it is popped.
FORGE_API void uiPushFont(UIFontHandle* font); // NULL for default font
FORGE_API void uiPopFont();

FORGE_API UIFontHandle* uiGetFont(); // get current font

/****************************************************************************/
// MARK: - Draw Lists
/****************************************************************************/

// previous implementation did not expose underlying draw lists, but something to consider

/****************************************************************************/
// MARK: - Forge UI Data Structures
/****************************************************************************/

typedef struct UserInterfaceDesc
{
    Renderer*      pRenderer = NULL;
    PipelineCache* pCache = NULL;
    char const*    mSettingsFilename = nullptr;

    uint32_t* pFontIds = nullptr; // ids returned by FontSystem
    uint32_t  mFontIdsCount = 0;
    uint32_t  mSelectedFontIdIndex = 0; // index of the font id in mFontIds which will be used for UI
    float     mFontHeight = 14.0f;      // max height of the font

    uint32_t mMaxUserTextures = 20u;

    uint32_t mFrameCount = 2u;
    bool     mEnableDocking = false;
    bool     mCompactLayout = false;
} UserInterfaceDesc;

typedef struct UserInterfaceLoadDesc
{
    PipelineCache* pCache;
    uint32_t       mLoadType;    // enum ReloadType
    uint32_t       mColorFormat; // enum TinyImageFormat
    uint32_t       mWidth;
    uint32_t       mHeight;
    uint32_t       mDisplayWidth;
    uint32_t       mDisplayHeight;
    struct
    {
        // The world-space position of the UI layer when rendering in VR
        float3 mPosition;
        // The world-space scale of the UI layer when rendering in VR
        float  mScale;
    } mVR2DLayer;
} UserInterfaceLoadDesc;

/****************************************************************************/
// MARK: - Application Life Cycle
/****************************************************************************/

/// Initializes the Forge Rendering objects associated with the User Interface
/// To be called at application initialization time by the App Layer
FORGE_API void initUserInterface(UserInterfaceDesc* pDesc);

/// Frees Forge Rendering objects and memory associated with the User Interface
/// To be called at application shutdown time by the App Layer
FORGE_API void exitUserInterface();

/// Creates graphics pipelines associated with the User Interface
/// To be called at application load time by the App Layer
FORGE_API void loadUserInterface(const UserInterfaceLoadDesc* pDesc);

/// Destroys graphics pipelines associated with the User Interface
/// To be called at application unload time by the App Layer
FORGE_API void unloadUserInterface(uint32_t unloadType);

/// Binds the appropiate render target used for UI rendering. Will either pick a regular 2D render target or a compositor layer on VR
/// platforms
FORGE_API RenderTarget* cmdBeginDrawingUserInterface(Cmd* pCmd, SwapChain* pSwapchain, RenderTarget* pRenderTarget);

/// Renders defined ImGUI components and widgets using The Forge's Renderer
/// This function also handles rendering the Forge Profiler's UI Window.
/// it will use the current ImGUI state, and Due to the nature of ImGUI
/// not being thread safe, this call must be made on the main thread.
FORGE_API void cmdDrawUserInterface(Cmd* pCmd, RenderTarget* pRt, uint64_t profileToken = (uint64_t)-1);

// Flushes UI rendering and associated resources
FORGE_API void cmdEndDrawingUserInterface(Cmd* pCmd, SwapChain* pSwapchain);

/****************************************************************************/
// MARK: - Other User Interface Functionality
/****************************************************************************/

FORGE_API bool uiIsRenderingEnabled();
/// Toggle UI rendering, input processing still works (used to stop UI draws while taking screenshots)
FORGE_API void uiToggleRendering(bool enabled);

/// Returns true if any of the UI windows/widgets are currently hovered/active
FORGE_API bool uiIsFocused();

FORGE_API bool uiIsInitialized();
FORGE_API void uiForceReferesh();

/****************************************************************************/
// MARK: - Utilities for Generating Widgets from Reflected Structures
/****************************************************************************/

/// Generates TF UI widgets from a reflected type
/// It DOES allocate some memory, so make sure you store the result and free it with 'uiRemoveReflectedWidget' when done.
FORGE_API ReflectedWidgetData uiAddReflectedWidgetData(TypeInfoStruct* typeInfo, void* data);
/// Free all memory allocated with uiAddReflectedWidget
FORGE_API void                uiRemoveReflectedWidgetData(ReflectedWidgetData* data);

FORGE_API WidgetData* uiFindReflectedWidgetDataByOffset(ReflectedWidgetData* data, size_t offset);

void uiUpdateBasicWidget(WidgetData* pWidgetData, void* structData, bool* isWidgetChanged, bool* isWidgetHovered);

// ppForbiddenAttributes - last data must be NULL
void uiUpdateReflectedWidgets(ReflectedWidgetData* result, TypeInfoStruct* structType, void* structData,
                              const char** ppForbiddenAttributes);

float uiCalculateHeightReflectedWidgets(uint32_t widgetCount);

#endif // IUI_H
