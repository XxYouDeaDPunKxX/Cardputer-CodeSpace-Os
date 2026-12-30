#include "csos/external_display.hpp"

namespace csos {
namespace {
bool validRegion(PixelRegion r) {
    return r.x>=0 && r.y>=0 && r.width>0 && r.height>0 &&
        r.x<ExternalDisplay::Width && r.y<ExternalDisplay::Height &&
        r.width<=ExternalDisplay::Width-r.x && r.height<=ExternalDisplay::Height-r.y;
}
}

DisplayResult ExternalDisplay::fail() {
    state_ = State::Fault;
    return DisplayResult::Fault;
}

DisplayResult ExternalDisplay::initialize() {
    if (pending_ || image_.height) return DisplayResult::Busy;
    if (state_ == State::Ready) return DisplayResult::Ok;
    if (state_ == State::Fault) return DisplayResult::Fault;
    if (!port_.initialize()) return fail();
    state_ = State::Ready;
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::beginImage(PixelRegion r) {
    if(state_==State::Closed)return DisplayResult::NotReady;
    if(state_==State::Fault)return DisplayResult::Fault;
    if(pending_ || image_.height)return DisplayResult::Busy;
    if(!validRegion(r))return DisplayResult::Invalid;
    if(!port_.beginImage(r))return fail();
    image_=r;nextImageY_=r.y;
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::endImage() {
    if(state_==State::Closed)return DisplayResult::NotReady;
    if(state_==State::Fault)return DisplayResult::Fault;
    if(pending_)return DisplayResult::Busy;
    if(!image_.height || nextImageY_!=image_.y+image_.height)return DisplayResult::Invalid;
    return abortImage();
}

DisplayResult ExternalDisplay::abortImage() {
    if(pending_)return DisplayResult::Busy;
    if(image_.height) {port_.endImage();image_={};nextImageY_=0;}
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::present(PixelRegion r, const std::uint8_t* bytes, std::size_t size) {
    if (state_ == State::Closed) return DisplayResult::NotReady;
    if (state_ == State::Fault) return DisplayResult::Fault;
    if (pending_) return DisplayResult::Busy;
    if (!bytes || !validRegion(r))
        return DisplayResult::Invalid;
    const auto required = static_cast<std::size_t>(r.width) * r.height * 2;
    if (size != required || size > MaxRegionBytes) return DisplayResult::Invalid;
    if(image_.height && (r.x!=image_.x || r.width!=image_.width || r.y!=nextImageY_ ||
        r.height>image_.y+image_.height-nextImageY_))return DisplayResult::Invalid;
    if (!port_.submit(r, bytes, size)) return fail();
    pending_ = true;
    if(image_.height)nextImageY_+=r.height;
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::pollCompletion() {
    return completion(false);
}

DisplayResult ExternalDisplay::waitCompletion() {
    return completion(true);
}

DisplayResult ExternalDisplay::completion(bool wait) {
    if (state_ == State::Closed) return DisplayResult::NotReady;
    if (state_ == State::Fault) return DisplayResult::Fault;
    if (pending_) {
        if (!(wait?port_.waitCompletion():port_.completed())) return DisplayResult::Busy;
        pending_ = false;
    }
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::readTouch(RawTouch& out) {
    out = {};
    const auto completion = pollCompletion();
    if (completion != DisplayResult::Ok) return completion;
    RawTouch sample;
    if (!port_.readTouch(sample)) return fail();
    if (!sample.pressed) { out.contact=sample.contact; return DisplayResult::Ok; }
    if (sample.x > 4095 || sample.y > 4095) return DisplayResult::Invalid;
    out = sample;
    out.contact = true;
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::close() {
    if (state_ == State::Closed) return DisplayResult::Ok;
    if (pending_) {
        if (!port_.completed()) return DisplayResult::Busy;
        pending_ = false;
    }
    if(abortImage()!=DisplayResult::Ok)return DisplayResult::Busy;
    if (!port_.close()) return fail();
    state_ = State::Closed;
    return DisplayResult::Ok;
}

DisplayResult ExternalDisplay::setBrightness(std::uint8_t value) {
    if(state_==State::Closed)return DisplayResult::NotReady;
    if(state_==State::Fault)return DisplayResult::Fault;
    return port_.setBrightness(value)?DisplayResult::Ok:DisplayResult::Fault;
}

} // namespace csos
