#pragma once
// The NDK types the aidl compiler generates for the TV tuner HAL's
// android.hardware.tv.tuner.AudioPresentation (AudioPreselection,
// AudioPreselectionLabel, AudioPreselectionRenderingIndicationType), which
// the media JNI's AudioPresentation helper converts from. There is no tuner
// here; the types are those of the AIDL definitions, for the conversion code.
#include <cstdint>
#include <string>
#include <vector>
namespace aidl::android::hardware::tv::tuner {
enum class AudioPreselectionRenderingIndicationType : int32_t {
    NOT_INDICATED = 0, REAR = 1, STEREO = 2, TWO_DIMENSIONAL = 3, THREE_DIMENSIONAL = 4, HEADPHONE = 5,
};
struct AudioPreselectionLabel {
    std::string language;
    std::string text;
};
struct AudioPreselection {
    int32_t preselectionId = 0;
    std::vector<AudioPreselectionLabel> labels;
    std::string language;
    AudioPreselectionRenderingIndicationType renderingIndication = AudioPreselectionRenderingIndicationType::NOT_INDICATED;
    bool hasAudioDescription = false;
    bool hasSpokenSubtitles = false;
    bool hasDialogueEnhancement = false;
};
struct AudioPresentation {
    AudioPreselection preselection;
    int32_t ac4ShortProgramId = -1;
};
}  // namespace aidl::android::hardware::tv::tuner
