#include "csos/local_interaction.hpp"
#include <cstring>

namespace csos {
HomeIntent HomeInput::activate(const HomeView& displayed,const HomeState& current,std::uint32_t now) const {
    const bool primary=focus_==HomeFocus::Primary;
    const auto action=primary?displayed.primary:HomeAction::Manage;
    if((primary?!displayed.primaryEnabled:!displayed.manageEnabled) || !homeActionAllowed(action,displayed.context,current,now))return {};
    return {true,action,displayed.context};
}
HomeIntent HomeInput::tap(int x,int y,const HomeView& displayed,const HomeState& current,std::uint32_t now) {
    HomeFocus hit;if(!homeHit(x,y,hit))return {};focus_=hit;return activate(displayed,current,now);
}
HomeIntent HomeInput::accept(const LocalKey& key, const HomeView& displayed,
                            const HomeState& current, std::uint32_t now) {
    if (key.event.edge != KeyEdge::Down) return {};
    switch (key.event.key) {
    case Key::Tab: case Key::Semicolon: case Key::Period: case Key::Comma: case Key::Slash:
        focus_ = homeNextFocus(focus_); return {};
    case Key::R: return {true, HomeAction::CheckStatus, current.context()};
    case Key::Option: return {true, HomeAction::Manage, current.context()};
    case Key::Enter: return activate(displayed,current,now);
    default: return {};
    }
}

bool TextEditor::begin(const char* initial, char* draft, std::size_t capacity, bool) {
    if (!initial || !draft || capacity == 0) return false;
    std::size_t length = 0;
    while (length < capacity && initial[length]) ++length;
    if (length == capacity) return false;
    const auto source = reinterpret_cast<std::uintptr_t>(initial);
    const auto destination = reinterpret_cast<std::uintptr_t>(draft);
    // Difference-based overlap check avoids pointer ordering or end overflow.
    if (destination >= source ? destination - source <= length : source - destination < capacity) return false;
    std::memcpy(draft, initial, length + 1);
    draft_ = draft; capacity_ = capacity; length_ = length;
    visible_ = true;
    status_ = TextEditStatus::Editing;
    return true;
}

void TextEditor::accept(const LocalKey& key) {
    if (status_ != TextEditStatus::Editing) return;
    if (key.event.edge == KeyEdge::Reset) { status_ = TextEditStatus::Cancelled; return; }
    if (key.event.edge != KeyEdge::Down) return;
    if (key.event.key == Key::Option || (key.event.key == Key::Grave && key.fn)) {
        status_ = TextEditStatus::Cancelled;
    } else if (key.event.key == Key::Enter) {
        status_ = TextEditStatus::Accepted;
    } else if (key.event.key == Key::Tab) {
        // Device values remain visible while editing, including credentials.
    } else if (key.event.key == Key::Backspace) {
        if (length_) draft_[--length_] = 0;
    } else if (key.text >= 32 && key.text < 127 && length_ < capacity_ - 1) {
        draft_[length_++] = key.text;
        draft_[length_] = 0;
    }
}
} // namespace csos
