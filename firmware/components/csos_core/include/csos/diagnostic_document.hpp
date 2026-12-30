#pragma once
#include "csos/device_resource_snapshot.hpp"
#include "csos/diagnostics.hpp"
#include "csos/guide.hpp"
#include "csos/home_view.hpp"

namespace csos {
enum class DiagnosticDocumentKind : std::uint8_t {Diagnostics,Measures,Events,DeviceInfo};
struct DiagnosticFacts {
    HomeView home{};
    DeviceResourceSnapshot device{};
    int batteryPercent=-1,rssi=-128;
    unsigned channel=0;
    std::uint32_t address=0;
    bool frameReady=false,videoSample=false,calibrationValid=false;
    float fps=-1,receivedKiBs=-1;
};
struct DiagnosticDocumentView {
    std::uint32_t revision=0;
    std::uint32_t controls=0;
    DiagnosticDocumentKind kind=DiagnosticDocumentKind::Diagnostics;
    unsigned page=0,pages=0,rows=0;
    bool inSession=false;
    std::uint64_t logRevision=0;
    char title[32]{},lines[4][64]{};
};
std::array<MenuControl,4> diagnosticControls(const DiagnosticDocumentView&);
Key diagnosticControlHit(const DiagnosticDocumentView&,int x,int y);
// App-task owner. Copy facts, measure one page; no all-page allocation or I/O.
class DiagnosticDocument {
public:
    explicit DiagnosticDocument(GuideMeasure measure=nullptr):measure_(measure){}
    bool open(DiagnosticDocumentKind,bool inSession);
    void close() {view_={};}
    void update(const DiagnosticFacts&,const DiagnosticSnapshot&);
    bool accept(const LocalKey&,const DiagnosticDocumentView& shown);
    bool controlsCurrent(const DiagnosticDocumentView& shown) const;
    const DiagnosticDocumentView& view() const {return view_;}
private:
    bool page(DiagnosticDocumentKind,unsigned,bool inSession);
    GuideMeasure measure_;
    DiagnosticFacts facts_{};
    DiagnosticSnapshot log_{};
    DiagnosticDocumentView view_{};
    // Single app-task owner: bounded formatting workspace stays off nested
    // navigation/printf stacks. The visible page changes only after success.
    DiagnosticDocumentView working_{};
    char text_[4][96]{};
    std::uint32_t sequence_=0,controlSequence_=0;
};
} // namespace csos
