// SpectroCraft Mobile - unit tests for choosing the input
// (mobile/src/AudioRoute.h).
#include <JuceHeader.h>
#include "AudioRoute.h"

namespace
{
class InputTests : public juce::UnitTest
{
public:
    InputTests() : juce::UnitTest ("input choice", "SpectroCraftMobile") {}

    void runTest() override
    {
        using scm::route::preferredInputIndex;

        beginTest ("the MVX2U is found by name, however it is written");
        {
            expectEquals (preferredInputIndex ({ "iPhone Microphone  (Built-in)", "MVX2U  (USB)" }), 1);
            expectEquals (preferredInputIndex ({ "Shure MVX2U Gen 2  (USB)", "Microphone" }), 0);
            expectEquals (preferredInputIndex ({ "Built-in mic", "mvx-2u" }), 1);
            expectEquals (preferredInputIndex ({ "MV7+  (USB)", "AirPods Pro  (Bluetooth)" }), -1);
            expectEquals (preferredInputIndex ({}), -1);
        }

        beginTest ("without routes (Android, desktop) the route calls answer at once and never call back");
        if (! scm::route::platformHasRoutes())
        {
            int changes = 0;
            scm::route::setChangeCallback ([&changes] { ++changes; });
            scm::route::refresh();
            scm::route::requestMeasurementMode();
            int answers = 0;
            bool answer = true;
            scm::route::selectInput ("any", [&] (bool ok) { ++answers; answer = ok; });
            expect (answers == 1 && ! answer, "selectInput answers false at once where there are no routes");
            expect (scm::route::availableInputs().empty() && scm::route::currentInputId().isEmpty()
                    && scm::route::currentOutputName().isEmpty());
            expectEquals (changes, 0);   // nothing is posted where there are no routes
            scm::route::setChangeCallback (nullptr);
        }
    }
};

static InputTests inputTests;
} // namespace
