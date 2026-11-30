// WXPlane on another plugin's screen. A plugin that wants the weather window's contents on a surface of its own (XPTablet shows
// them on the cockpit tablet) sends WXPlane this message from inside its own drawing callback, once per surface per frame:
//     XPLMSendMessageToPlugin(XPLMFindPluginBySignature(WXPLANE_SIGNATURE), WXPLANE_MSG_EMBED, &request);
// Before sending, the caller sets OpenGL's modelview matrix so that the origin is the top-left corner of the area, x runs right,
// y runs DOWN, and one unit is one pixel of the surface being drawn. WXPlane draws its screen into widthPx x heightPx there (no
// scissor test is used: everything is clipped to the area before it reaches OpenGL) and sets `handled`. A WXPlane too old to know
// the message leaves `handled` at 0. The same struct is in XPTablet's source: change both together and raise `version`.
#pragma once
#include <cstddef>

#define WXPLANE_SIGNATURE "com.wxplane.xp12.noaa"
#define WXPLANE_MSG_EMBED 0x01575850   /* plugin-defined messages must be above 0x00FFFFFF */

struct WxEmbedRequest {
    int structSize;        // sizeof(WxEmbedRequest)
    int version;           // 1, or 2 (keys and the part shown, below)
    float widthPx, heightPx;   // the area, in the units of the caller's matrix
    float pixelsPerUnit;   // real screen pixels per unit (1 on a panel texture, the UI scale in a window): for crisp text
    float mouseX, mouseY;  // the pointer in the area (same units, from its top-left corner, y down); far outside when not over it
    int mouseDown;         // the pointer is pressed
    float wheel;           // mouse wheel clicks since the last frame (up positive)
    float brightness;      // 0..1: the screen's brightness (colours are scaled by it)
    int frame;             // X-Plane's cycle number: a second request in the same frame repeats the picture on another surface
    int handled;           // out: WXPlane sets 1
    // version 2 (a caller of version 1 sends the struct only this far: WXPlane reads past it only when structSize covers it)
    float visibleHeightPx; // the area is laid out at heightPx, but drawn (and pressed) only above this: the caller's own on-screen
                           // keyboard covers the rest. 0: all of it
    int keyCount;          // keys typed since the last frame, in keys[] (the same in a second request of the frame: used once)
    unsigned int keys[32]; // a character (32 and up), or WXK_BACKSPACE 8, WXK_TAB 9, WXK_ENTER 13, WXK_ESCAPE 27, WXK_DELETE 127,
                           // WXK_LEFT 0x1C, WXK_RIGHT 0x1D, WXK_HOME 0x01, WXK_END 0x05
    int wantsText;         // out: a text field of WXPlane's (the airport search) is being typed in: show your keys, send them here
};
#define WXK_BACKSPACE 8
#define WXK_TAB 9
#define WXK_ENTER 13
#define WXK_ESCAPE 27
#define WXK_DELETE 127
#define WXK_LEFT 0x1C
#define WXK_RIGHT 0x1D
#define WXK_HOME 0x01
#define WXK_END 0x05
// the size of a version 1 request (a caller from before keys)
#define WX_EMBED_V1_SIZE ((int)offsetof(WxEmbedRequest, visibleHeightPx))
