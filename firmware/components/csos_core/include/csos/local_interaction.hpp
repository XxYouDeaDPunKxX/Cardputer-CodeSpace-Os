#pragma once
#include "csos/home_view.hpp"
#include "csos/local_keys.hpp"
#include <cstddef>

namespace csos {
inline constexpr int LocalListTop=43,LocalListPitch=38;
struct HomeIntent {
    bool requested = false;
    HomeAction action = HomeAction::CheckStatus;
    std::uint32_t context = 0;
};
// Route local events here exclusively while Home owns the keyboard.
class HomeInput {
public:
    HomeIntent accept(const LocalKey&, const HomeView& displayed, const HomeState& current, std::uint32_t now);
    HomeIntent tap(int x,int y,const HomeView& displayed,const HomeState& current,std::uint32_t now);
    HomeFocus focus() const { return focus_; }
private:
    HomeIntent activate(const HomeView&,const HomeState&,std::uint32_t now) const;
    HomeFocus focus_ = HomeFocus::Primary;
};
enum class TextEditStatus : std::uint8_t { Inactive, Editing, Accepted, Cancelled };
class TextEditor {
public:
    // Draft storage must outlive this edit and not overlap initial. Invalid
    // begin leaves both storage and any previous edit unchanged.
    bool begin(const char* initial, char* draft, std::size_t capacity, bool secret);
    void accept(const LocalKey&);
    TextEditStatus status() const { return status_; }
    const char* value() const { return draft_ ? draft_ : ""; }
    bool visible() const { return visible_; }
private:
    char* draft_ = nullptr;
    std::size_t capacity_ = 0, length_ = 0;
    TextEditStatus status_ = TextEditStatus::Inactive;
    bool visible_ = false;
};
} // namespace csos
