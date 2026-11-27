#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#include <cstdint>

namespace eng {

class Input {
public:
    void BeginFrame(HWND hwnd);
    void EndFrame();

    void OnKeyDown(uint8_t vk);
    void OnKeyUp(uint8_t vk);
    void OnMouseButton(int button, bool isDown);
    void OnMouseWheel(float delta);
    void Reset();

    void SetCursorLocked(HWND hwnd, bool locked);
    bool IsCursorLocked() const { return m_cursorLocked; }

    bool IsKeyDown(int vk) const;
    bool IsKeyPressed(int vk) const;
    bool IsKeyReleased(int vk) const;
    bool IsMouseDown(int button) const;

    float GetAxis(int vkPos, int vkNeg) const;
    float MouseDeltaX() const { return m_mouseDx; }
    float MouseDeltaY() const { return m_mouseDy; }
    float WheelDelta() const { return m_wheelDelta; }

private:
    std::array<uint8_t, 256> m_down{};
    std::array<uint8_t, 256> m_prevDown{};
    std::array<uint8_t, 3>   m_mouseDown{};
    float m_mouseDx    = 0.0f;
    float m_mouseDy    = 0.0f;
    float m_wheelDelta = 0.0f;
    bool  m_cursorLocked = false;
    bool  m_skipNextDelta = false;
};

} // namespace eng
