#include <JuceHeader.h>

#if JucePlugin_Build_Standalone

juce::JUCEApplicationBase* juce_CreateApplication();

namespace
{
constexpr int duplicateInstanceExitCode = 73;
const char* const standaloneProcessLockName = "com.audiotranssampler.transsampler.standalone";
}

extern "C" JUCE_MAIN_FUNCTION
{
    juce::InterProcessLock processLock(standaloneProcessLockName);
    if (!processLock.enter(0))
        return duplicateInstanceExitCode;

    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return juce::JUCEApplicationBase::main(JUCE_MAIN_FUNCTION_ARGS);
}

#endif
