#pragma once
// The F1 menu's logo: the game's own, from the player's disc (tools/make_menu_logo.py, logo.cmake; menu_logo.cpp).

struct ImDrawList;

namespace menu_logo
{
    // Its width at a height, in pixels (0: this build has no logo, the menu shows the word instead).
    float widthAt(float height);
    // Drawn with its top left corner there. Inside an ImGui frame, the window thread; false when there is no logo.
    bool draw(ImDrawList *list, float x, float y, float height);
}
