// SpectroCraft - range indicators: the desktop's Application half (what a
// view of the active document shows). The drawing and picking are in
// TrackIndicators.cpp, shared with the mobile app (issue #174).
#include "TrackIndicators.h"
#include "Application.h"
#include "Appearance.h"

namespace sc::ind
{
std::vector<Indicator> forView (const Application& app, const std::vector<Marker>* markers)
{
    const FileDoc* d = app.doc();
    auto out = collect (app.settings.showMarkerIndicators ? markers : nullptr,
                        (app.settings.showTranscriptIndicators && d != nullptr) ? &d->sctt.segments : nullptr);
    // Window > Configuration (issue #234): the transcription segments' colour.
    for (auto& it : out)
        if (it.kind == Kind::transcription) it.colour = sc::look::get().transcription;
    return out;
}

std::vector<StoredRange> storedRangesForView (const Application& app)
{
    return app.storedCurveRanges ? app.storedCurveRanges() : std::vector<StoredRange> {};
}
} // namespace sc::ind
