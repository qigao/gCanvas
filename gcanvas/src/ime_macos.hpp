#ifndef GCANVAS_IME_MACOS_HPP
#define GCANVAS_IME_MACOS_HPP

#include <cstdint>
#include <memory>
#include <string>

struct GLFWwindow;

namespace gcanvas::detail
{
    class NativeCallbackErrorState;
    class WindowListenerState;

    // The GLFW Cocoa view and listener owner outlive this main-thread adapter.
    class MacIme final
    {
    public:
        MacIme(GLFWwindow* window, WindowListenerState& listeners, NativeCallbackErrorState& errors);
        ~MacIme() noexcept;
        MacIme(const MacIme&) = delete;
        MacIme& operator=(const MacIme&) = delete;

        std::uint64_t active_id() const noexcept;
        std::string shifted_key_name(int scancode, bool released) const;
        std::uint64_t begin_key_input(int scancode, bool released);
        void synchronize(std::uint64_t owner, double x, double y);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}

#endif
