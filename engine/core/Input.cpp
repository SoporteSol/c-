#include "engine/core/Input.h"

namespace eng {

void Input::BeginFrame(HWND hwnd) {
    m_mouseDx = 0.0f;
    m_mouseDy = 0.0f;

    if (!m_cursorLocked || !hwnd || GetForegroundWindow() != hwnd) {
        return;
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;

    POINT center{ cw / 2, ch / 2 };
    ClientToScreen(hwnd, &center);

    POINT cur{};
    if (GetCursorPos(&cur)) {
        if (!m_skipNextDelta) {
            m_mouseDx = static_cast<float>(cur.x - center.x);
            m_mouseDy = static_cast<float>(cur.y - center.y);
        }
        m_skipNextDelta = false;
    }
    SetCursorPos(center.x, center.y);
}

void Input::EndFrame() {
    m_prevDown = m_down;
    m_wheelDelta = 0.0f;
}

void Input::OnKeyDown(uint8_t vk) {
    m_down[vk] = 1;
}

void Input::OnKeyUp(uint8_t vk) {
    m_down[vk] = 0;
}

void Input::OnMouseButton(int button, bool isDown) {
    if (button >= 0 && button < 3) {
        m_mouseDown[button] = isDown ? 1 : 0;
    }
}

void Input::OnMouseWheel(float delta) {
    m_wheelDelta += delta;
}

void Input::Reset() {
    m_down.fill(0);
    m_prevDown.fill(0);
    m_mouseDown.fill(0);
    m_mouseDx = 0.0f;
    m_mouseDy = 0.0f;
    m_wheelDelta = 0.0f;
}

void Input::SetCursorLocked(HWND hwnd, bool locked) {
    if (m_cursorLocked == locked) return;
    m_cursorLocked = locked;
    if (locked) {
        while (ShowCursor(FALSE) >= 0) {}
        m_skipNextDelta = true;
        if (hwnd && GetForegroundWindow() == hwnd) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            POINT center{ (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
            ClientToScreen(hwnd, &center);
            SetCursorPos(center.x, center.y);
        }
    } else {
        while (ShowCursor(TRUE) < 0) {}
    }
}

bool Input::IsKeyDown(int vk) const {
    return (vk >= 0 && vk < 256) ? (m_down[vk] != 0) : false;
}

bool Input::IsKeyPressed(int vk) const {
    return (vk >= 0 && vk < 256) ? (m_down[vk] != 0 && m_prevDown[vk] == 0) : false;
}

bool Input::IsKeyReleased(int vk) const {
    return (vk >= 0 && vk < 256) ? (m_down[vk] == 0 && m_prevDown[vk] != 0) : false;
}

bool Input::IsMouseDown(int button) const {
    return (button >= 0 && button < 3) ? (m_mouseDown[button] != 0) : false;
}

float Input::GetAxis(int vkPos, int vkNeg) const {
    float v = 0.0f;
    if (IsKeyDown(vkPos)) v += 1.0f;
    if (IsKeyDown(vkNeg)) v -= 1.0f;
    return v;
}

} // namespace eng
