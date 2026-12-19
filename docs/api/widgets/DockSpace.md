# `DockSpace`

Workspace docking container with arbitrary splits, tabbed groups, keyboard switching, and accessible tab/splitter roles.

- **ID**: `LNV_WIDGET_DOCK_SPACE` (`41`)
- **Base**: `Control`
- **Category**: `container` · **Content**: `none` · **Focusable**: `true` · **Stability**: `experimental` (since `0.5`)

## Properties

| Name | Macro | Type | Default | Flags | Description |
|---|---|---|---|---|---|
| `tabBarHeight` | `LNV_PROP_TAB_BAR_HEIGHT` | `Float` | `28.0` | bindable | Height of each tabbed group header bar in DIP. |
| `splitterThickness` | `LNV_PROP_SPLITTER_THICKNESS` | `Float` | `4.0` | bindable | Visual and layout thickness of each split divider bar in DIP. |
| `allowFloating` | `LNV_PROP_ALLOW_FLOATING` | `Bool` | `true` | bindable | Whether panels in this DockSpace may be detached into floating viewports. |
| `allowClose` | `LNV_PROP_ALLOW_CLOSE` | `Bool` | `true` | bindable | Whether closable panels display a close button and accept close requests. |

## Events

| Name | Macro | Routing | Description |
|---|---|---|---|
| `onLayoutChange` | `LNV_UI_EVENT_LAYOUT_CHANGE` | `bubble` | Raised when panels are added, removed, re-docked, or split ratios change. |
| `onPanelClose` | `LNV_UI_EVENT_PANEL_CLOSE` | `bubble` | Raised when the user requests closing a closable panel; does not auto-remove the panel. |
| `onActivePanelChange` | `LNV_UI_EVENT_ACTIVE_PANEL_CHANGE` | `bubble` | Raised when the active panel changes. |

## States

`hover`, `focused`, `focusVisible`, `disabled`
