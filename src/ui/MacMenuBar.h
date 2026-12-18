#pragma once

#include <functional>
#include <memory>

namespace voxrack {

class MacMenuBar
{
public:
    explicit MacMenuBar (std::function<void()> showWindow);
    ~MacMenuBar();

private:
    struct Native;
    std::unique_ptr<Native> native_;
};

} // namespace voxrack
