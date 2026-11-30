#include "../delaypress_input.hpp"
#include "../launcher_commands.hpp"
#include <cassert>
int main() {
    using kalwer::delaypress::parse;
    auto request=parse("/delaypress enter 20s");
    assert(request && request->key.linux_code==KEY_ENTER && request->seconds==20 && !request->mouse);
    auto reverse=parse("/delaypress 20s enter");
    assert(reverse && reverse->key.linux_code==KEY_ENTER && reverse->seconds==20);
    assert(parse("/delaypress 20 Enter")->seconds==20);
    assert(parse("/delaypress Return 1S") && parse("/delaypress Space 86400"));
    auto left=parse("/delaypress mouse1 2s");
    assert(left && left->mouse && left->mouse->linux_code==BTN_LEFT && left->mouse->x11_button==1 &&
           left->seconds==2 && !left->stroke);
    auto right=parse("/delaypress 3S MOUSE2");
    assert(right && right->mouse && right->mouse->linux_code==BTN_RIGHT && right->mouse->x11_button==3 &&
           right->seconds==3);
    assert(parse("/delaypress mouse3 1")->mouse->linux_code==BTN_MIDDLE);
    assert(parse("/delaypress mouse4 1")->mouse->linux_code==BTN_SIDE);
    assert(parse("/delaypress mouse5 1")->mouse->linux_code==BTN_EXTRA);
    for (auto command : {"/delaypress", "/delaypress enter", "/delaypress enter 0s",
         "/delaypress enter 3.9s", "/delaypress tab -2", "/delaypress enter 86401s",
         "/delaypress unknown 2s", "/delaypress mouse6 2s", "/delaypress mouse1 0s", "/delaypress enter 2s extra", "/delaypress enter 100000000000000s"})
        assert(!parse(command));
    auto commands=kalwer::matching_commands("/delaypress enter 20s");
    assert(commands.size()==1 && commands[0]->name=="/delaypress");
}
