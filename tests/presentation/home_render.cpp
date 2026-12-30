#include "csos/local_renderer.hpp"
#include "csos/calibration_setup.hpp"
#include "csos/device_recovery.hpp"
#include <limits>
#include <M5GFX.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (false)

using namespace csos;
constexpr unsigned Width = 320, Height = 240;

template<class View>
static std::vector<std::uint8_t> frame(LocalRasterizer& painter, const View& view, unsigned rows) {
    std::vector<std::uint8_t> image(Width * Height * 2);
    for (unsigned top = 0; top < Height; top += rows)
        CHECK(painter.render(view, top, std::min(rows, Height - top),
                             image.data() + top * Width * 2, image.size() - top * Width * 2));
    return image;
}

static void savePpm(const std::filesystem::path& path, const std::vector<std::uint8_t>& image) {
    std::ofstream output(path, std::ios::binary);
    CHECK(output.good());
    output << "P6\n320 240\n255\n";
    for (std::size_t i = 0; i < image.size(); i += 2) {
        const unsigned pixel = (image[i] << 8) | image[i + 1];
        const char rgb[]{static_cast<char>(((pixel >> 11) & 31) * 255 / 31),
                         static_cast<char>(((pixel >> 5) & 63) * 255 / 63),
                         static_cast<char>((pixel & 31) * 255 / 31)};
        output.write(rgb, sizeof rgb);
    }
    CHECK(output.good());
}

static HomeView scenario(unsigned index) {
    HomeState state;
    if (index != 0) state.network(true);
    if (index == 1 || index == 6) state.observeHost(HostPhase::Stopped, 1, state.context());
    if (index == 2) state.observeHost(HostPhase::Starting, 1, state.context());
    if (index == 3 || index == 4 || index == 7) state.observeHost(HostPhase::Running, 1, state.context());
    if (index == 4 || index == 7) state.observeDesktop(DesktopPhase::Ready, 1, state.context());
    if (index == 5) state.observeDesktop(DesktopPhase::AccessRejected, 1, state.context());
    if (index == 6) state.requestStart(2);
    const char* network = index == 7 ? "12345678901234567890123456789012" : "sample-network";
    return homeView(state, 2, network, index == 7 ? HomeFocus::Manage : HomeFocus::Primary);
}

static void raster_bounds_and_guard_bytes(LocalRasterizer& painter) {
    const auto view = scenario(4);
    std::array<std::uint8_t, Width * 6 * 2 + 2> buffer;
    buffer.fill(0xA5);
    CHECK(!painter.render(view, 0, 0, buffer.data() + 1, buffer.size() - 2));
    CHECK(!painter.render(view, 0, 7, buffer.data() + 1, buffer.size() - 2));
    CHECK(!painter.render(view, UINT_MAX, 1, buffer.data() + 1, buffer.size() - 2));
    CHECK(!painter.render(view, 239, 2, buffer.data() + 1, buffer.size() - 2));
    CHECK(!painter.render(view, 0, 6, buffer.data() + 1, Width * 6 * 2 - 1));
    CHECK(!painter.render(view, 0, 6, nullptr, Width * 6 * 2));
    auto malformed = view;
    std::fill(std::begin(malformed.network), std::end(malformed.network), 'x');
    CHECK(!painter.render(malformed, 0, 6, buffer.data() + 1, buffer.size() - 2));
    CHECK(std::all_of(buffer.begin(), buffer.end(), [](auto value) { return value == 0xA5; }));
    CHECK(painter.render(view, 0, 6, buffer.data() + 1, buffer.size() - 2));
    CHECK(buffer.front() == 0xA5 && buffer.back() == 0xA5);
    buffer.fill(0xA5);
    CHECK(painter.render(view, 239, 1, buffer.data() + 1, buffer.size() - 2));
    CHECK(std::all_of(buffer.begin() + Width * 2 + 1, buffer.end(), [](auto value) { return value == 0xA5; }));
}

static void actual_font_fits_the_reference_controls() {
    M5Canvas measure;
    measure.setFont(&fonts::Font4);
    measure.setTextSize(0.72f);
    for (unsigned i = 0; i < 8; ++i) CHECK(measure.textWidth(homeText(homePrimaryText(scenario(i)))) <= 167);
    measure.setTextSize(0.65f);
    CHECK(measure.textWidth(homeText(HomeText::Manage)) <= 103);
    measure.setTextSize(0.70f);
    for (auto text : {HomeText::WaitingNetwork, HomeText::WaitingCodespace, HomeText::AccessRejected,
                     HomeText::CheckingRequest, HomeText::NeedsCheck}) CHECK(measure.textWidth(homeText(text)) <= 193);
}

static void reference_colors_and_focus(LocalRasterizer& painter) {
    auto view = scenario(4);
    const auto primary = frame(painter, view, 6);
    const auto pixel = [](const auto& image, unsigned x, unsigned y) {
        const auto offset = (y * Width + x) * 2;
        return (image[offset] << 8) | image[offset + 1];
    };
    CHECK(pixel(primary, 0, 0) == 0x0000); // background, RGB565
    CHECK(pixel(primary, 50, 179) == 0x6FF5); // reference action fill, wire byte order
    CHECK(pixel(primary, 50, 174) == 0xFFFF); // primary focus outline
    CHECK(pixel(primary, 230, 174) != 0xFFFF);
    view.focus = HomeFocus::Manage;
    const auto manage = frame(painter, view, 6);
    CHECK(pixel(manage, 50, 174) == 0x6FF5);
    CHECK(pixel(manage, 230, 174) == 0xFFFF);
    // A network label can alter only its bounded value rectangle.
    std::fill(std::begin(view.network), std::end(view.network) - 1, 'W');
    const auto longName = frame(painter, view, 6);
    for (unsigned y = 0; y < Height; ++y)
        for (unsigned x = 0; x < Width; ++x)
            if (x < 116 || x >= 309 || y < 68 || y >= 91)
                CHECK(pixel(manage, x, y) == pixel(longName, x, y));
}

#include "setup_render_checks.hpp"
#include "menu_render_checks.hpp"
#include "hud_render_checks.hpp"
#include "access_render_checks.hpp"
#include "wifi_recovery_render_checks.hpp"
#include "device_recovery_render_checks.hpp"
#include "operational_hud_checks.hpp"
#include "guide_render_checks.hpp"
#include "diagnostic_render_checks.hpp"
static void manual_network_busy_states_do_not_offer_another_action(LocalRasterizer& painter,const std::filesystem::path& output) {
    auto view=scenario(0); view.manageEnabled=false; view.networkAttempt=7;
    view.phase=HomePhase::ChangingNetwork; view.primary=HomeAction::CancelNetworkChange;
    CHECK(homePrimaryText(view)==HomeText::CancelNetworkChange);
    M5Canvas measure; measure.setFont(&fonts::Font4); measure.setTextSize(.72f);
    for(auto text:{HomeText::CancelNetworkChange,HomeText::RestoringNetwork,HomeText::DisconnectingNetwork})
        CHECK(measure.textWidth(homeText(text))<=167);
    const char* names[]{"network-changing","network-restoring","network-disconnecting"};
    for(unsigned i=0;i<3;++i) {
        view.phase=i==0?HomePhase::ChangingNetwork:i==1?HomePhase::RestoringNetwork:HomePhase::DisconnectingNetwork;
        view.primaryEnabled=i==0;
        const auto pixels=frame(painter,view,6); CHECK(pixels==frame(painter,view,1));
        const unsigned manageFill=(180*320+200)*2;
        CHECK(pixels[manageFill]==0 && pixels[manageFill+1]==0);
        savePpm(output/(std::string(names[i])+".ppm"),pixels);
    }
    std::puts("Network transaction Home: 3 TFT busy/restore/disconnect states, disabled Manage and strip seams passed.");
}
static void desktop_connection_wait_retains_home_and_exposes_only_cancellation(LocalRasterizer& painter,const std::filesystem::path& output) {
    auto view=scenario(4);view.manageEnabled=false;view.primary=HomeAction::CancelDesktop;
    const HomePhase phases[]{HomePhase::ConnectingDesktop,HomePhase::AuthenticatingDesktop,HomePhase::ClosingDesktop};
    const HomeText expected[]{HomeText::ConnectingDesktop,HomeText::AuthenticatingDesktop,HomeText::ClosingDesktop};
    const char* names[]{"desktop-connecting","desktop-authenticating","desktop-closing"};
    M5Canvas measure;measure.setFont(&fonts::Font4);measure.setTextSize(.72f);
    CHECK(measure.textWidth(homeText(HomeText::CancelDesktop))<=167);
    for(unsigned i=0;i<3;++i) {
        view.phase=phases[i];view.primaryEnabled=i!=2;
        CHECK(homeDesktopText(view)==expected[i]);
        CHECK(homePrimaryText(view)==(i==2?HomeText::ClosingDesktop:HomeText::CancelDesktop));
        const auto image=frame(painter,view,6);CHECK(image==frame(painter,view,1));
        savePpm(output/(std::string(names[i])+".ppm"),image);
    }
    std::puts("Desktop connection Home: source connect/auth/cancel wait, disabled tools and strip seams passed.");
}

static void checked_device_save_failure_is_visible_on_both_local_surfaces(LocalRasterizer& painter,const std::filesystem::path& output) {
    LocalNavigation nav;MenuContext context{1,true,false,true};nav.open(true);
    for(unsigned i=0;i<3;++i)menuPress(nav,context,Key::Tab);
    menuPress(nav,context,Key::Enter);menuPress(nav,context,Key::Tab);menuPress(nav,context,Key::Enter);
    for(unsigned i=0;i<3;++i)menuPress(nav,context,Key::Tab);
    auto view=menuView(nav,context);const auto normal=hudFrame(painter,view,0,6);view.saveFailed=true;
    const auto failed=hudFrame(painter,view,0,6);CHECK(failed!=normal && failed==hudFrame(painter,view,0,1));
    saveHud(output/"hud-settings-not-saved.ppm",failed);
    view.identity.context.inSession=false;const auto tft=frame(painter,view,6);CHECK(tft==frame(painter,view,1));
    savePpm(output/"menu-settings-not-saved.ppm",tft);
    M5Canvas measure;measure.setFont(&fonts::Font4);measure.setTextSize(.55f);CHECK(measure.textWidth("Save failed")<=97);
    measure.setTextSize(.50f);CHECK(measure.textWidth("Settings save failed; current values applied")<=304);
    std::puts("Device save failure: TFT/HUD notices, font fit and strip seams passed.");
}
static void source_light_adjustment_renders_value_segments_and_save_failure(LocalRasterizer& painter,const std::filesystem::path& output) {
    MenuView view;view.identity.page=MenuPage::Light;view.identity.context.inSession=true;
    view.lightTarget=LocalAction::TftBrightness;view.brightnessPercent=100;std::strcpy(view.title,"TFT brightness");
    const auto full=hudFrame(painter,view,0,6);view.brightnessPercent=10;
    const auto low=hudFrame(painter,view,0,6);CHECK(full!=low && low==hudFrame(painter,view,0,1));
    CHECK(full[60*240+220]!=low[60*240+220]);
    saveHud(output/"hud-tft-brightness.ppm",low);
    view.saveFailed=true;const auto failed=hudFrame(painter,view,0,6);CHECK(failed!=low && failed==hudFrame(painter,view,0,1));
    saveHud(output/"hud-brightness-save-failed.ppm",failed);
    view.lightFailed=true;const auto lightError=hudFrame(painter,view,0,6);
    CHECK(lightError!=failed && lightError==hudFrame(painter,view,0,1));
    saveHud(output/"hud-brightness-control-failed.ppm",lightError);view.lightFailed=false;
    view.identity.context.inSession=false;const auto tftLow=frame(painter,view,6);view.brightnessPercent=100;
    const auto tftFull=frame(painter,view,6);CHECK(tftFull!=tftLow && tftFull==frame(painter,view,1));
    savePpm(output/"tft-brightness.ppm",tftFull);
    std::array<std::uint16_t,1440> guard{};guard.fill(0xA5A5);
    view.identity.context.inSession=true;view.brightnessPercent=0;
    CHECK(!painter.renderHud(view,0,0,6,guard.data(),guard.size()));
    CHECK(std::all_of(guard.begin(),guard.end(),[](auto p){return p==0xA5A5;}));
    std::puts("Source light adjustment: TFT/HUD percent, segments, save failure, validation and strip seams passed.");
}
static void checkCalibration(LocalRasterizer& painter,const std::filesystem::path& output) {
    CalibrationView view;view.revision=1;view.connectRequested=true;
    const auto offer=frame(painter,view,6);CHECK(offer==frame(painter,view,1));savePpm(output/"calibration-offer.ppm",offer);
    view.skipSelected=true;const auto skip=frame(painter,view,6);CHECK(skip!=offer);savePpm(output/"calibration-skip.ppm",skip);
    view.offer=false;view.pen.stage=PenCalibrationStage::Checking;view.pen.run=1;view.pen.target=2;
    view.pen.total=8;view.pen.position=2;view.pen.crosshair={311,8};
    const auto corner=frame(painter,view,6);CHECK(corner==frame(painter,view,1));savePpm(output/"calibration-upper-right.ppm",corner);
    const auto pixel=[&](unsigned x,unsigned y){const auto n=(y*320+x)*2;return unsigned(corner[n])<<8|corner[n+1];};
    CHECK(pixel(311,8)!=0 && pixel(311,1)!=0 && pixel(318,8)!=0);
    view.pen.acquired=true;CHECK(frame(painter,view,6)!=corner);
    view.pen.stage=PenCalibrationStage::Review;view.pen.target=0;view.pen.total=0;view.pen.crosshair={};view.pen.acquired=false;
    view.pen.errors={8,2.226367627,3.970659747};
    const auto review=frame(painter,view,6);CHECK(review==frame(painter,view,1));savePpm(output/"calibration-review.ppm",review);
    view.pen.saveResult=BlobResult::CommitFailed;const auto failure=frame(painter,view,6);CHECK(failure!=review);savePpm(output/"calibration-save-failed.ppm",failure);
    view.pen.saveResult=BlobResult::Corrupt;const auto blocked=frame(painter,view,6);CHECK(blocked!=failure);savePpm(output/"calibration-storage-invalid.ppm",blocked);
    view.replaceDamaged=true;const auto replace=frame(painter,view,6);
    CHECK(replace!=blocked && replace==frame(painter,view,1));savePpm(output/"calibration-replace-warning.ppm",replace);
    view.pen.saveResult=BlobResult::CommitFailed;const auto replaceFailed=frame(painter,view,6);
    CHECK(replaceFailed!=replace);savePpm(output/"calibration-replace-failed.ppm",replaceFailed);
    std::array<std::uint8_t,3840> guarded;guarded.fill(0xA5);
    view.pen.errors.rms=std::numeric_limits<double>::quiet_NaN();
    CHECK(!painter.render(view,0,6,guarded.data(),guarded.size()));
    CHECK(std::all_of(guarded.begin(),guarded.end(),[](auto b){return b==0xA5;}));
    std::puts("Calibration raster: offer/focus/source corner/independent review/error/guard and strip seams passed.");
}
int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::filesystem::path output = argv[1];
    std::filesystem::create_directories(output);
    LocalRasterizer painter;
    checkGuide(painter,output);
    checkDiagnostics(painter,output);
    checkCalibration(painter,output);
    raster_bounds_and_guard_bytes(painter);
    actual_font_fits_the_reference_controls();
    reference_colors_and_focus(painter);
    const char* names[]{"offline","stopped","starting","waiting","ready","access-rejected","request-pending","long-network"};
    for (unsigned i = 0; i < 8; ++i) {
        const auto view = scenario(i);
        const auto sixRows = frame(painter, view, 6);
        CHECK(sixRows == frame(painter, view, 1));
        CHECK(sixRows == frame(painter, view, LocalRasterizer::MaxTftRows));
        CHECK(std::any_of(sixRows.begin(), sixRows.end(), [](auto value) { return value != 0; }));
        savePpm(output / (std::string(names[i]) + ".ppm"), sixRows);
    }
    checkSetup(painter, output);
    checkMenus(painter, output);
    checkHud(painter, output);
    source_light_adjustment_renders_value_segments_and_save_failure(painter,output);
    checkHudSetup(painter, output);
    checkHudNetworkConfirmation(painter, output);
    checkAccess(painter, output);
    checkWifiRecovery(painter,output);
    checkDeviceRecovery(painter,output);
    checkOperationalHud(painter,output);
    for(bool online:{false,true}) {
        auto home=scenario(online?4:0);home.online=online;
        const auto image=hudFrame(painter,home,0,6);
        CHECK(image==hudFrame(painter,home,0,1));
        saveHud(output/(online?"hud-home-online.ppm":"hud-home-offline.ppm"),image);
    }
    auto savedHome=scenario(4);std::strcpy(savedHome.notice,"Touch calibration saved");
    savePpm(output/"calibration-saved-home.ppm",frame(painter,savedHome,6));
    auto failedHome=scenario(0);std::strcpy(failedHome.notice,"Wi-Fi connection failed; check network");
    savePpm(output/"wifi-failed-home.ppm",frame(painter,failedHome,6));

    checked_device_save_failure_is_visible_on_both_local_surfaces(painter,output);
    manual_network_busy_states_do_not_offer_another_action(painter,output);
    desktop_connection_wait_retains_home_and_exposes_only_cancellation(painter,output);
    std::puts("Home raster: 8 real-M5GFX states, strip seams, text fit and guard bytes passed.");
}
