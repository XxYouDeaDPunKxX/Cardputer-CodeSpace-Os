#include "csos/local_navigation.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <type_traits>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#condition); std::exit(1); } } while (0)

int main() {
    using namespace csos;
    // Product callers may select the existing microphone diagnostic, but must
    // not be able to acquire a second, experimental controller menu surface.
    CHECK((!std::is_constructible_v<LocalNavigation,bool,bool>));
    MenuContext context{17,true,true,true};
    for (bool diagnostic : {false,true}) {
        LocalNavigation navigation(diagnostic);
        navigation.open(true);
        CHECK(navigation.page()==MenuPage::Quick && navigation.count()==5);
        for(unsigned index=0;index<navigation.count();++index) {
            const auto item=navigation.item(index,context);
            CHECK(std::strstr(item.label,"BLE")==nullptr);
            CHECK(std::strstr(item.label,"Bluetooth")==nullptr);
        }
        navigation.close();
        CHECK(navigation.page()==MenuPage::Closed);
        navigation.open(false);
        CHECK(navigation.page()==MenuPage::Tools && navigation.count()==5);
    }
    std::puts("PASS product navigation: stable menus without an experimental controller interface");
}
