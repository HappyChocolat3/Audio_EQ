/* C API over the Audio_EQ core, for the C# UI (P/Invoke) and other languages.
 * One source of truth: the UI draws curves and reads/writes profile files
 * with exactly the code the APO runs. */
#ifndef AEQ_CAPI_H
#define AEQ_CAPI_H

#ifdef _WIN32
#define AEQ_API __declspec(dllexport)
#else
#define AEQ_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define AEQ_MAX_FILTERS 32
#define AEQ_NAME_LEN 128
#define AEQ_API_VERSION 1

/* Plain-old-data mirror of aeq::Profile. Field order is ABI: keep the C#
 * struct (ui/AudioEQ/Native.cs) in sync. All doubles, int32 flags. */
typedef struct AeqFilter {
    int type; /* 0 peaking,1 lowshelf,2 highshelf,3 lowpass,4 highpass,5 notch,6 bandpass,7 allpass */
    int enabled;
    double freq;
    double gainDb;
    double q;
} AeqFilter;

typedef struct AeqProfile {
    char name[AEQ_NAME_LEN]; /* UTF-8, NUL-terminated */
    int bypass;
    int numFilters;
    double preampDb;
    double graphicDb[10];
    double bassBoostDb;
    double bassBoostFreq;
    double smartBassDb;
    double smartBassFreq;
    double bassHarmonics;
    double clarityDb;
    double stereoWidth;
    double crossfeed;
    int environment; /* 0 off,1 room,2 living,3 hall,4 cave,5 arena,6 bathroom */
    int loudnessEq;
    double reverbRoomSize;
    double reverbDamping;
    double reverbWet;
    double reverbWidth;
    double loudnessTargetDb;
    double loudnessMaxGainDb;
    int limiter;
    int reserved0;
    double limiterCeilingDb;
    double outputDb;
    AeqFilter filters[AEQ_MAX_FILTERS];
} AeqProfile;

AEQ_API int aeq_api_version(void);
AEQ_API int aeq_profile_size(void); /* sizeof(AeqProfile), to verify the C# layout */

AEQ_API void aeq_profile_default(AeqProfile* out);

/* Parse profile text (also AutoEQ / Equalizer APO files) on top of `inout`.
 * Returns 1 on success, 0 if nothing usable was found. */
AEQ_API int aeq_profile_parse(const char* text, AeqProfile* inout);

/* Serialize. Returns the length needed (excluding NUL); writes at most cap bytes. */
AEQ_API int aeq_profile_write(const AeqProfile* p, char* buf, int cap);

/* Small-signal magnitude response in dB at n frequencies. */
AEQ_API void aeq_profile_response(const AeqProfile* p, double sampleRate, const double* freqs, double* outDb, int n);

/* Preamp that keeps the static EQ curve at or below 0 dB. */
AEQ_API double aeq_suggested_preamp(const AeqProfile* p);

/* Built-in presets. */
AEQ_API int aeq_preset_count(void);
AEQ_API int aeq_preset_get(int index, AeqProfile* out);

/* Apply an environment preset (sets reverb fields). */
AEQ_API void aeq_profile_set_environment(AeqProfile* p, int environment);

#ifdef __cplusplus
}
#endif

#endif
