#include "csos/ble_controller.hpp"

// Retained by this isolated link probe only; never called by the application.
extern "C" bool csos_ble_lifetime_link(bool enable) {
    auto& owner=csos::bleController();
    return enable?owner.begin():owner.close();
}
