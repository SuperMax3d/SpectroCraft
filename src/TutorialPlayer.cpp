// SpectroCraft - the timing of a Help tutorial (issue #238); see include/TutorialPlayer.h
#include "TutorialPlayer.h"

namespace sc::help
{

void TutorialPlayer::start (const Tutorial& t)
{
    if (active()) stop();
    tut_ = t;
    from_ = { -1.0f, -1.0f };
    step_ = -1;
    waiting_ = false;
    if (tut_.steps.empty())
    {
        state_ = State::stopped;
        host.finished (tut_.id, true);
        return;
    }
    state_ = State::playing;
    tryEnterStep (0);
}

void TutorialPlayer::pause()
{
    if (state_ != State::playing) return;
    state_ = State::paused;
    host.pauseSpeech (true);
}

void TutorialPlayer::resume()
{
    if (state_ != State::paused) return;
    state_ = State::playing;
    host.pauseSpeech (false);
}

void TutorialPlayer::stop()
{
    if (! active()) return;
    finish (false);
}

void TutorialPlayer::finish (bool completed)
{
    state_ = State::stopped;
    host.stopSpeech();
    host.showSubtitle ({});
    host.showPointer ({}, -1.0f, false);
    const auto id = tut_.id;
    step_ = -1;
    waiting_ = false;
    host.finished (id, completed);
}

bool TutorialPlayer::tryEnterStep (int i)
{
    const auto& text = tut_.steps[(size_t) i].text;
    waiting_ = text.isNotEmpty() && ! host.speechReady (text);
    if (waiting_) return false;
    enterStep (i);
    return true;
}

void TutorialPlayer::enterStep (int i)
{
    step_ = i;
    t_ = 0.0;
    performed_ = false;
    const auto& s = tut_.steps[(size_t) i];
    host.showSubtitle (s.text);
    if (s.text.isNotEmpty()) host.speak (s.text);
    to_ = s.target.isNotEmpty() ? host.targetPoint (s.target) : juce::Point<float> { -1.0f, -1.0f };
    if (to_.x >= 0.0f && from_.x < 0.0f)
        from_ = to_ + juce::Point<float> (-60.0f, 40.0f);   // the first glide comes from a little away
    if (to_.x < 0.0f)
    {
        host.perform (s);   // no target: at once
        performed_ = true;
    }
}

double TutorialPlayer::stepDuration() const
{
    if (step_ < 0 || step_ >= numSteps()) return 0.0;
    const auto& s = tut_.steps[(size_t) step_];
    double d = s.seconds;
    if (to_.x >= 0.0f) d = std::max (d, kMoveSeconds + kClickSeconds + 0.6);
    const double speech = s.text.isNotEmpty() ? host.speechSeconds (s.text) : 0.0;
    if (speech > 0.0) d = std::max (d, speech + 0.4);
    return d;
}

double TutorialPlayer::progress() const
{
    if (! active() || numSteps() == 0) return 0.0;
    const double d = stepDuration();
    const double within = d > 0.0 ? std::clamp (t_ / d, 0.0, 1.0) : 1.0;
    return std::clamp (((double) step_ + within) / (double) numSteps(), 0.0, 1.0);
}

void TutorialPlayer::advance (double dt)
{
    if (state_ != State::playing) return;
    if (step_ < 0)
    {
        tryEnterStep (0);   // the first subtitle's speech was not ready at start
        return;
    }
    t_ += std::max (0.0, dt);
    const auto& s = tut_.steps[(size_t) step_];
    if (to_.x >= 0.0f)
    {
        // The glide (eased), then the click ring, then the pointer rests there.
        const double m = std::clamp (t_ / kMoveSeconds, 0.0, 1.0);
        const float e = (float) (m * m * (3.0 - 2.0 * m));
        const auto p = from_ + (to_ - from_) * e;
        const double c = (t_ - kMoveSeconds) / kClickSeconds;
        host.showPointer (p, (c >= 0.0 && c <= 1.0) ? (float) c : -1.0f, true);
        if (! performed_ && t_ >= kMoveSeconds)
        {
            host.perform (s);
            performed_ = true;
            if (state_ != State::playing) return;   // the action stopped it
        }
    }
    if (t_ >= stepDuration())
    {
        if (step_ + 1 >= numSteps())
        {
            finish (true);
            return;
        }
        const auto from = to_.x >= 0.0f ? to_ : from_;
        const auto prev = from_;
        from_ = from;
        if (! tryEnterStep (step_ + 1))
            from_ = prev;   // held on this step (its pointer stays) until the next speech is made
    }
}

} // namespace sc::help
