#include "audio/effects.h"
#include "libraries/xaudio.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

// XAudio's effect 3, the reverb. The lines, gains and filters are the Xbox's, one sample of latency each included.
namespace
{
constexpr uint32_t kFrame = audio::kFrameSamples;
constexpr float kRate = 48000.0f;
constexpr uint32_t kReverbTail = 3750; // frames

// Indexed by a channel's position or position matrix, 0 to 30.
constexpr float kReverbTailGain[31] = { // 0x820F83F8
    0.999f, 0.97f, 0.95f, 0.92f, 0.9f,  0.85f, 0.8f, 0.75f, 0.7f, 0.6f, 0.5f,  0.55f, 0.6f,  0.65f, 0.7f, 0.75f,
    0.8f,   0.85f, 0.9f,  0.95f, 0.99f, 0.95f, 0.9f, 0.85f, 0.8f, 0.75f, 0.7f, 0.65f, 0.62f, 0.6f,  0.6f,
};
constexpr float kReverbRearTailGain[31] = { // 0x820F84B0
    -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f, -0.999f,
    -0.95f,  -0.9f,   -0.85f,  -0.8f,   -0.75f,  -0.7f,   -0.6f,   -0.5f,   -0.45f,  -0.5f,   -0.55f,
    -0.6f,   -0.65f,  -0.7f,   -0.75f,  -0.8f,   -0.85f,  -0.9f,   -0.95f,  -0.999f,
};
constexpr float kReverbEarlyTapGain[31] = { // 0x820F8568
    -0.3f,   -0.29f,  -0.28f,  -0.27f, -0.264f, -0.25f,  -0.24f,  -0.22f,  -0.192f, -0.17f,   -0.144f,
    -0.13f,  -0.12f,  -0.11f,  -0.096f, -0.082f, -0.072f, -0.06f,  -0.048f, -0.04f,  -0.035f, -0.03f,
    -0.025f, -0.02f,  -0.015f, -0.01f, -0.007f, -0.005f, -0.0024f, -0.0024f, -0.0024f,
};
constexpr float kReverbCrossMixGain[31] = { // 0x820F85E8
    -0.168f, -0.18f,  -0.2f,   -0.22f, -0.24f, -0.27f,  -0.3f,   -0.28f,  -0.264f, -0.25f,  -0.24f,
    -0.23f,  -0.216f, -0.2f,   -0.192f, -0.175f, -0.168f, -0.155f, -0.144f, -0.13f, -0.12f, -0.11f,
    -0.096f, -0.085f, -0.072f, -0.06f, -0.048f, -0.04f, -0.03f,  -0.02f,  -0.012f,
};
constexpr float kReverbOwnMixGain[31] = { // 0x820F8668
    -0.024f, -0.03f, -0.036f, -0.042f, -0.048f, -0.08f, -0.12f, -0.15f, -0.18f, -0.21f, -0.24f,
    -0.27f,  -0.3f,  -0.33f,  -0.36f,  -0.42f,  -0.48f, -0.45f, -0.42f, -0.39f, -0.36f, -0.33f,
    -0.3f,   -0.27f, -0.24f,  -0.22f,  -0.2f,   -0.18f, -0.15f, -0.1f,  -0.06f,
};
constexpr float kReverbLongTapGain[31] = { // 0x820F8720
    0.125f,   0.140625f, 0.15625f,  0.171875f, 0.1875f,  0.21875f,   0.25f,    0.296875f,  0.34375f,  0.375f, 0.40625f,
    0.46875f, 0.5f,      0.53125f,  0.5625f,   0.59375f, 0.625f,     0.65625f, 0.6875f,    0.71875f,  0.75f,  0.765625f,
    0.78125f, 0.796875f, 0.8125f,   0.828125f, 0.8359375f, 0.84375f, 0.8515625f, 0.859375f, 0.875f,
};
constexpr float kReverbDiffusionGain[16] = { // 0x820F9080
    0.0f,       0.015625f,  0.03125f,   0.046875f, 0.0703125f, 0.09375f, 0.125f, 0.15625f,
    0.1953125f, 0.234375f,  0.2734375f, 0.3125f,   0.375f,     0.4375f,  0.5f,   0.625f,
};

// The tail's equaliser: by low cutoff, by high cutoff, or by gain and cutoff.
constexpr float kReverbDampBack[15] = { // 0x820F8474
    0.858459473f, 0.799255371f, 0.75189209f,  0.710449219f, 0.669006348f, 0.633483887f, 0.603881836f, 0.574279785f,
    0.550598145f, 0.526916504f, 0.503234863f, 0.485473633f, 0.467712402f, 0.449951172f, 0.432189941f,
};
constexpr float kReverbHighDirect[15] = { // 0x820F852C
    0.14151001f,  0.200714111f, 0.248077393f, 0.289520264f, 0.330963135f, 0.366485596f, 0.396087646f, 0.425689697f,
    0.449371338f, 0.473052979f, 0.496734619f, 0.51449585f,  0.53225708f,  0.550018311f, 0.567779541f,
};
constexpr float kReverbLowDelayed[13][10] = { // 0x820F87D8
    {-0.98815918f, -0.983428955f, -0.978942871f, -0.974304199f, -0.969909668f, -0.965515137f, -0.961242676f,
     -0.956970215f, -0.952789307f, -0.948730469f},
    {-0.986236572f, -0.980712891f, -0.975463867f, -0.970062256f, -0.964935303f, -0.95980835f, -0.954833984f,
     -0.949829102f, -0.944946289f, -0.940216064f},
    {-0.98425293f, -0.977966309f, -0.971954346f, -0.965820312f, -0.959960938f, -0.954101562f, -0.948364258f,
     -0.942657471f, -0.937103271f, -0.931671143f},
    {-0.983276367f, -0.976593018f, -0.970214844f, -0.963653564f, -0.957427979f, -0.951202393f, -0.945159912f,
     -0.939086914f, -0.933166504f, -0.927398682f},
    {-0.982299805f, -0.975219727f, -0.968444824f, -0.961547852f, -0.954956055f, -0.948364258f, -0.941925049f,
     -0.93548584f, -0.929229736f, -0.923126221f},
    {-0.981506348f, -0.974121094f, -0.967041016f, -0.95980835f, -0.952941895f, -0.946044922f, -0.939331055f,
     -0.932617188f, -0.926086426f, -0.919708252f},
    {-0.981109619f, -0.973571777f, -0.966339111f, -0.958984375f, -0.951934814f, -0.944915771f, -0.938049316f,
     -0.931182861f, -0.924530029f, -0.917999268f},
    {-0.980712891f, -0.973022461f, -0.965637207f, -0.958099365f, -0.950927734f, -0.943756104f, -0.936767578f,
     -0.929748535f, -0.922943115f, -0.916290283f},
    {-0.98034668f, -0.972473145f, -0.96496582f, -0.957275391f, -0.949951172f, -0.942626953f, -0.93548584f,
     -0.928344727f, -0.921386719f, -0.914611816f},
    {-0.98034668f, -0.972473145f, -0.96496582f, -0.957275391f, -0.949951172f, -0.942626953f, -0.93548584f,
     -0.928344727f, -0.921386719f, -0.914611816f},
    {-0.98034668f, -0.972473145f, -0.96496582f, -0.957275391f, -0.949951172f, -0.942626953f, -0.93548584f,
     -0.928344727f, -0.921386719f, -0.914611816f},
    {-0.98034668f, -0.972473145f, -0.96496582f, -0.957275391f, -0.949951172f, -0.942626953f, -0.93548584f,
     -0.928344727f, -0.921386719f, -0.914611816f},
    {-0.98034668f, -0.972473145f, -0.96496582f, -0.957275391f, -0.949951172f, -0.942626953f, -0.93548584f,
     -0.928344727f, -0.921386719f, -0.914611816f},
};
constexpr float kReverbHighBack[13][10] = { // 0x820F89E0
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.98034668f, 0.972473145f, 0.96496582f, 0.957275391f, 0.949951172f, 0.942626953f, 0.93548584f, 0.928344727f,
     0.921386719f, 0.914611816f},
    {0.980712891f, 0.972839355f, 0.965637207f, 0.958099365f, 0.950927734f, 0.943756104f, 0.936767578f, 0.929748535f,
     0.922943115f, 0.916290283f},
    {0.981109619f, 0.973571777f, 0.966339111f, 0.958984375f, 0.951934814f, 0.944915771f, 0.938049316f, 0.931182861f,
     0.924530029f, 0.917999268f},
    {0.981903076f, 0.97467041f, 0.96774292f, 0.960662842f, 0.953948975f, 0.94720459f, 0.940643311f, 0.934051514f,
     0.92767334f, 0.921417236f},
    {0.982696533f, 0.975769043f, 0.969024658f, 0.962371826f, 0.955932617f, 0.949493408f, 0.943206787f, 0.936920166f,
     0.93081665f, 0.924835205f},
};
constexpr float kReverbHighDelayed[9][15] = { // 0x820F8BE8
    {0.00421142997f, 0.0209350605f, 0.100891113f, 0.0994262695f, 0.0911254883f, 0.0785522535f, 0.0641479492f,
     0.0462951697f, 0.0294494592f, 0.0103149395f, 0.467437744f, 0.485473633f, 0.503601074f, 0.52166748f, 0.555389404f},
    {0.00180054002f, 0.0320129395f, 0.038970951f, 0.0393676795f, 0.0338439904f, 0.0241394006f, 0.0124206496f,
     0.292816162f, 0.317108154f, 0.341552734f, 0.36618042f, 0.384613037f, 0.403259277f, 0.421905518f, 0.440582275f},
    {-0.00659180013f, 0.00259398995f, 0.00653075986f, 0.00585938012f, 0.000427249994f, 0.14050293f, 0.167755127f,
     0.195831299f, 0.218811035f, 0.242156982f, 0.270507812f, 0.283996582f, 0.302185059f, 0.320526123f, 0.341918945f},
    {-0.0634460375f, -0.0569458008f, -0.0423889197f, -0.0240783691f, -0.00140380999f, 0.0209655799f, 0.04150391f,
     0.0636291504f, 0.0823364332f, 0.101776123f, 0.12210083f, 0.13772583f, 0.153778076f, 0.170196533f, 0.186920166f},
    {-0.0909118727f, -0.103637703f, -0.105133057f, -0.100708008f, -0.0915222168f, -0.0801086426f, -0.0682983398f,
     -0.054595951f, -0.0422363319f, -0.0287475605f, -0.0142211895f, -0.0026855499f, 0.00939941034f, 0.0186157208f,
     0.035247799f},
    {-0.104400627f, -0.127471924f, -0.138519287f, -0.143005371f, -0.142974854f, -0.139434814f, -0.134155273f,
     -0.126831055f, -0.119567871f, -0.111022949f, -0.101379387f, -0.0933837891f, -0.0847167969f, -0.0754394531f,
     -0.0657348633f},
    {-0.113708504f, -0.145507812f, -0.164581299f, -0.176727295f, -0.184814453f, -0.188873291f, -0.189483643f,
     -0.188415527f, -0.186218262f, -0.182739258f, -0.178131104f, -0.173828125f, -0.168914795f, -0.163391113f,
     -0.157165527f},
    {-0.11819458f, -0.154083252f, -0.177185059f, -0.193328857f, -0.205718994f, -0.213378906f, -0.217712402f,
     -0.220153809f, -0.22076416f, -0.220275879f, -0.218566895f, -0.216522217f, -0.213867188f, -0.210540771f,
     -0.206604004f},
    {-0.120483398f, -0.158477783f, -0.183685303f, -0.201904297f, -0.21661377f, -0.226409912f, -0.23260498f,
     -0.236999512f, -0.239257812f, -0.240325928f, -0.240356445f, -0.239532471f, -0.238098145f, -0.236053467f,
     -0.233428955f},
};
constexpr float kReverbDampDirect[9][15] = { // 0x820F8E28
    {0.121368408f, 0.113189697f, 0.0888366699f, 0.0930175781f, 0.0979919434f, 0.102935791f, 0.107574463f, 0.112731934f,
     0.11730957f, 0.122314453f, 0.0643920898f, 0.0643005371f, 0.0642089769f, 0.0641479492f, 0.0640563965f},
    {0.123413093f, 0.107788093f, 0.108032227f, 0.110015869f, 0.11340332f, 0.117248543f, 0.121185303f, 0.0740356371f,
     0.0732727125f, 0.0725708008f, 0.0719299316f, 0.071502693f, 0.071105957f, 0.0707397535f, 0.0703735426f},
    {0.131103516f, 0.123382568f, 0.121795647f, 0.122497559f, 0.124816887f, 0.0903320312f, 0.0877990723f, 0.0856018066f,
     0.0840454102f, 0.0826721191f, 0.0812988281f, 0.0805358887f, 0.0797119066f, 0.0789489672f, 0.0782470703f},
    {0.226623535f, 0.174530029f, 0.150756836f, 0.136352539f, 0.125518799f, 0.118225098f, 0.113128662f, 0.108734131f,
     0.105621338f, 0.102844238f, 0.100311279f, 0.0986022875f, 0.0969543532f, 0.0954589769f, 0.0940246582f},
    {0.349639893f, 0.258544922f, 0.216949463f, 0.191680908f, 0.172790527f, 0.159973145f, 0.151062012f, 0.1434021f,
     0.137969971f, 0.133087158f, 0.128692627f, 0.125640869f, 0.122833252f, 0.120178223f, 0.117675781f},
    {0.472625732f, 0.34262085f, 0.28314209f, 0.247070312f, 0.220092773f, 0.201782227f, 0.189025879f, 0.178070068f,
     0.170318604f, 0.163330078f, 0.157043457f, 0.152709961f, 0.148651123f, 0.144866943f, 0.141326904f},
    {0.636993408f, 0.454589844f, 0.371459961f, 0.320922852f, 0.28314209f, 0.257507324f, 0.239654541f, 0.224273682f,
     0.213470459f, 0.203704834f, 0.194915771f, 0.188781738f, 0.183105469f, 0.177825928f, 0.172851562f},
    {0.759338379f, 0.538513184f, 0.4375f, 0.376373291f, 0.330352783f, 0.299255371f, 0.277618408f, 0.25894165f,
     0.245758057f, 0.233947754f, 0.223236084f, 0.21585083f, 0.208984375f, 0.202545166f, 0.196502686f},
    {0.84173584f, 0.594482422f, 0.481750488f, 0.413146973f, 0.361877441f, 0.327087402f, 0.302886963f, 0.282043457f,
     0.26739502f, 0.254119873f, 0.242218018f, 0.233917236f, 0.226196289f, 0.218994141f, 0.212280273f},
};

template <typename T, size_t N>
constexpr const T& At(const T (&table)[N], uint32_t index)
{
    return table[index < N ? index : N - 1];
}

// The table at 0x820F6DE8: 1, then the primes up to 9973.
constexpr uint32_t kPrimeCount = 1230;
struct PrimeTable
{
    uint32_t primes[kPrimeCount];
    PrimeTable()
    {
        primes[0] = 1;
        uint32_t count = 1;
        for (uint32_t n = 2; count < kPrimeCount; ++n)
        {
            bool prime = true;
            for (uint32_t i = 1; i < count && primes[i] * primes[i] <= n; ++i)
            {
                if (n % primes[i] == 0)
                {
                    prime = false;
                    break;
                }
            }
            if (prime)
                primes[count++] = n;
        }
    }
};

// 0x8266A098. A prime next to the value, though not always the nearest; up to 9973.
uint32_t Math_NearestPrime(uint32_t value)
{
    static const PrimeTable table;
    if (value <= 1)
        return 1;
    if (value >= 9973)
        return 9973;
    uint32_t low = 0;
    uint32_t high = kPrimeCount - 1;
    uint32_t middle = 1;
    for (;;)
    {
        const uint32_t last = middle;
        middle = (low + high) >> 1;
        const uint32_t prime = table.primes[middle];
        if (prime == value)
            return prime;
        if (prime > value)
            high = middle - 1;
        else
            low = middle + 1;
        if (middle == last)
            return prime;
    }
}

uint32_t PrimeLength(float samples)
{
    return Math_NearestPrime(static_cast<uint32_t>(samples));
}

float FromDecibels(float decibels)
{
    return static_cast<float>(std::pow(10.0, decibels * 0.05f));
}

template <uint32_t Size>
struct DelayLine
{
    uint32_t at = 0;
    float samples[Size] = {};

    // Before Write, so a delay of 0 reads the oldest sample.
    float Read(uint32_t delay) const { return samples[(at - delay) & (Size - 1)]; }
    void Write(float sample)
    {
        samples[at] = sample;
        at = (at + 1) & (Size - 1);
    }
};

template <uint32_t Size>
struct AllPass
{
    uint32_t delay;
    float forward;
    float back;
    float last = 0.0f;
    DelayLine<Size> line;

    AllPass(uint32_t length, float gain) : delay(length), forward(-gain), back(gain) {}
    void SetGain(float gain)
    {
        forward = -gain;
        back = gain;
    }
    void Next(float sample)
    {
        const float old = line.Read(delay);
        const float in = old * back + sample;
        line.Write(in);
        last = forward * in + old;
    }
    void Run(const float* in, float* out) // may be the same
    {
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            const float sample = in[i];
            out[i] = last;
            Next(sample);
        }
    }
};

// The two whose input reaches the output without the feedback.
template <uint32_t Size>
struct Lattice
{
    uint32_t delay;
    float direct = 0.618f;
    float back = 0.618f;
    float delayed = -0.618f;
    float last = 0.0f;
    DelayLine<Size> line;

    explicit Lattice(uint32_t length) : delay(length) {}
    void Next(float sample)
    {
        const float old = line.Read(delay);
        line.Write(back * old + sample);
        last = sample * direct + old * delayed;
    }
};

// One line read at two places.
template <uint32_t Size>
struct Taps
{
    uint32_t delay[2];
    float gain[2];
    float last[2] = {};
    DelayLine<Size> line;

    Taps(uint32_t first, float firstGain, uint32_t second, float secondGain)
        : delay{first, second}, gain{firstGain, secondGain}
    {
    }
    void Next(float sample)
    {
        last[0] = line.Read(delay[0]) * gain[0];
        last[1] = line.Read(delay[1]) * gain[1];
        line.Write(sample);
    }
    void Run(const float* in, float* first, float* second)
    {
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            first[i] = last[0];
            second[i] = last[1];
            Next(in[i]);
        }
    }
};

// One line whose first output is two neighbouring samples, and whose second is an early one.
template <uint32_t Size>
struct EarlyTaps
{
    uint32_t delay;
    float gain = 0.2f;
    float neighbourGain;
    uint32_t earlyDelay;
    float earlyGain = 0.0f;
    float last[2] = {};
    DelayLine<Size> line;

    EarlyTaps(uint32_t length, float secondGain, uint32_t early)
        : delay(length), neighbourGain(secondGain), earlyDelay(early)
    {
    }
    void Run(const float* in, float* main, float* early)
    {
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            main[i] = last[0];
            early[i] = last[1];
            last[0] = line.Read(delay - 1) * neighbourGain + line.Read(delay) * gain;
            last[1] = line.Read(earlyDelay) * earlyGain;
            line.Write(in[i]);
        }
    }
};

// A delay that fades to its new length over 5000 samples.
template <uint32_t Size>
struct FadingDelay
{
    float fade = 0.0f; // the old length's gain
    uint32_t current;
    uint32_t previous;
    uint32_t target;
    float last = 0.0f;
    DelayLine<Size> line;

    explicit FadingDelay(uint32_t length) : current(length), previous(length), target(length) {}
    void SetDelay(uint32_t length)
    {
        target = length;
        if (previous == current)
        {
            fade = 1.0f;
            current = length;
        }
    }
    void Run(const float* in, float* out)
    {
        uint32_t left = kFrame; // the samples until the fade is over
        if (previous != current)
            left = std::min(static_cast<uint32_t>(static_cast<int64_t>(fade * 10000.0f)) >> 1, kFrame);
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            if (i == left)
            {
                previous = current;
                current = target;
                fade = current != previous ? 1.0f : 0.0f;
            }
            const float sample = in[i];
            out[i] = last;
            if (previous == current)
                last = line.Read(current);
            else
            {
                last = line.Read(current) * (1.0f - fade) + line.Read(previous) * fade;
                fade -= 0.0002f;
            }
            line.Write(sample);
        }
    }
};

// Two one-pole low passes in a row.
struct RoomFilter
{
    float cutoff = 24000.0f;
    float room = 0.0f;
    float roomHF = 0.0f; // decibels, as room
    float state[2] = {};
    float gain = 1.0f;
    float pole = 0.0f;

    // 0x82659608
    void UpdateCoefficients()
    {
        const float total = roomHF + room;
        const float share = total < 0.0f ? room / total : 1.0f;
        const float angle = static_cast<float>(cutoff * 6.283185308 / kRate);
        const float high = static_cast<float>(
            std::sqrt(static_cast<float>(std::pow(10.0, (1.0f - share) * total * 0.1f))));
        gain = static_cast<float>(std::sqrt(static_cast<float>(std::pow(10.0, share * total * 0.05f))));
        if (high >= 0.995f)
        {
            pole = 0.0f;
            return;
        }
        const double cosine = static_cast<float>(std::cos(angle));
        const double a = high;
        const double root = std::sqrt((1.0 - cosine) * a * 2.0 - (1.0 - cosine * cosine) * (a * a));
        pole = static_cast<float>(1.0 - cosine * a - root) / static_cast<float>(1.0 - a);
    }
    void Set(float newCutoff, float newRoom, float newRoomHF)
    {
        cutoff = newCutoff;
        room = newRoom;
        roomHF = newRoomHF;
        UpdateCoefficients();
    }
    void Run(const float* in, float* out)
    {
        const float input = gain * (1.0f - pole);
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            const float sample = in[i];
            out[i] = state[1];
            state[1] = input * state[0] + pole * state[1];
            state[0] = pole * state[0] + input * sample;
        }
    }
};

// The tail's filters, which look back two samples.
struct Filter
{
    float direct;
    float delayed;
    float back;
    float last = 0.0f;
    float line[2] = {};

    Filter(float directGain, float delayedGain, float backGain)
        : direct(directGain), delayed(delayedGain), back(backGain)
    {
    }
    void Next(float sample)
    {
        const float in = line[1] * back + sample;
        last = direct * in + delayed * line[1];
        line[1] = line[0];
        line[0] = in;
    }
};

// What the reverb is computed from.
struct NativeParams
{
    uint32_t reflectionsDelay = 5; // milliseconds, as the other delays
    uint32_t reverbDelay = 5;
    uint32_t positionLeft = 6;
    uint32_t positionRight = 6;
    uint32_t positionMatrixLeft = 27; // the Xbox leaves the default of these two unset
    uint32_t positionMatrixRight = 27;
    uint32_t earlyDiffusion = 8;
    uint32_t lateDiffusion = 8;
    uint32_t lowEqGain = 8;
    uint32_t lowEqCutoff = 4;
    uint32_t highEqGain = 8;
    uint32_t highEqCutoff = 4;
    uint32_t rearDelay = 5;
    float roomFilterFreq = 5000.0f;
    float roomFilterMain = 0.0f; // decibels, as the other gains
    float roomFilterHF = 0.0f;
    float reflectionsGain = 0.0f;
    float reverbGain = 0.0f;
    float decayTime = 1.0f; // seconds
    float density = 100.0f;
    float roomSize = 100.0f; // feet
};

// What the game can pass as parameter 0.
struct PackedParams
{
    uint32_t reflectionsDelay;
    uint8_t reverbDelay;
    uint8_t rearDelay;
    uint8_t positionLeft;
    uint8_t positionRight;
    uint8_t positionMatrixLeft;
    uint8_t positionMatrixRight;
    uint8_t earlyDiffusion;
    uint8_t lateDiffusion;
    uint8_t lowEqGain;
    uint8_t lowEqCutoff;
    uint8_t highEqGain;
    uint8_t highEqCutoff;
    float roomFilterFreq;
    float roomFilterMain;
    float roomFilterHF;
    float reflectionsGain;
    float reverbGain;
    float decayTime;
    float density;
    float roomSize; // metres
};
static_assert(sizeof(PackedParams) == 48);

class Reverb
{
public:
    Reverb() { Reverb_SetNativeParams(NativeParams()); }

    void Reverb_SetNativeParams(const NativeParams& params);
    // 0x826508C0. rear can't overlap the inputs.
    void Process(const float* const input[2], float* const front[2], float* const rear[2]);

    float wet = 1.0f;

private:
    float reflectionsGain = 1.0f;
    // For each input: the reflections, each channel also hearing the other's.
    struct Side
    {
        FadingDelay<16384> reflectionsDelay{40};
        RoomFilter filter;
        EarlyTaps<512> taps{509, 0.4f, 1};
        AllPass<128> diffuse1;
        EarlyTaps<2048> longTaps;
        AllPass<256> diffuse2;
        AllPass<512> diffuse3;
        Taps<1024> toTail{1020, -0.7f, 1, 0.04375f};
        float mixGain[2] = {-0.0125f, -0.0675f}; // of diffuse1 to the other channel, and of diffuse2 to its own
        AllPass<512> output1;
        AllPass<512> output2;
        FadingDelay<256> rearDelay{20};

        Side(uint32_t length1, uint32_t longLength, uint32_t length2, uint32_t length3, uint32_t output1Length,
             uint32_t output2Length)
            : diffuse1(length1, 0.375f), longTaps(longLength, 0.6f, 600), diffuse2(length2, 0.5f),
              diffuse3(length3, 0.5f), output1(output1Length, 0.309f), output2(output2Length, 0.309f)
        {
        }
    };
    Side left{83, 2039, 211, 311, 131, 113};
    Side right{97, 1297, 223, 293, 107, 127};

    // The tail: a loop of these, in this order, that both sides feed.
    AllPass<512> allPass1{409, 0.618f};
    AllPass<512> allPass2{257, 0.5f};
    Filter low1{1.0f, 0.0f, 0.0f};
    Filter high1{0.23906f, -0.0901f, 0.98453f};
    Filter damp1{0.2006f, 0.0f, 0.76094f};
    Taps<4096> taps1{3432, 1.0f, 3432, 0.9999f};
    Filter decay1{0.0f, 0.6f, 0.0f};
    AllPass<512> allPass3{383, 0.618f};
    AllPass<512> allPass4{233, 0.5f};
    Filter low2{1.0f, 0.0f, 0.0f};
    Filter high2{0.23906f, -0.0901f, 0.98453f};
    Filter damp2{0.2006f, 0.0f, 0.76094f};
    Taps<4096> taps2{3820, 1.0f, 3820, 0.9999f};
    Filter decay2{0.0f, 0.6f, 0.0f};
    AllPass<2048> allPass5{1511, 0.618f};
    Lattice<2048> lattice1{1060};
    AllPass<2048> allPass6{853, 0.618f};
    AllPass<1024> allPass7{541, 0.5f};
    Taps<4096> taps3{1510, 1.0f, 1510, 0.9999f};
    Filter smooth1{0.3f, 0.3f, 0.0f};
    AllPass<2048> allPass8{1657, 0.618f};
    Lattice<2048> lattice2{1103};
    AllPass<2048> allPass9{887, 0.618f};
    AllPass<1024> allPass10{491, 0.5f};
    Taps<4096> taps4{1438, 1.0f, 1438, 0.9999f};
    Filter smooth2{-0.3f, -0.3f, 0.0f};
};

// 0x826583E8
void Reverb::Reverb_SetNativeParams(const NativeParams& params)
{
    uint32_t reverbDelay = 1;
    if (params.reverbDelay)
        reverbDelay = PrimeLength(static_cast<float>(params.reverbDelay) * kRate * 0.001f);
    reverbDelay = std::min(reverbDelay, 4095u);
    taps1.delay[1] = reverbDelay;
    taps2.delay[1] = reverbDelay;
    taps3.delay[1] = reverbDelay;
    taps4.delay[1] = reverbDelay;

    float size = params.roomSize * 0.01f;
    if (params.roomSize < 50.0f)
        size = (params.roomSize * 0.4f + 30.0f) * 0.01f;
    size = std::max(size * kRate * 0.0000208333331f, 0.3f);
    const float scale = std::clamp(size * 2.0f, 0.3f, 1.0f);

    // How much of each part of the tail there is, which grows with the density.
    float a = 0.0f;
    float b = 0.0f;
    float c = 0.0f;
    float e = 1.0f;
    if (params.density >= 75.0f)
    {
        a = (params.density - 75.0f) * 0.04f;
        b = 1.0f;
        c = 1.0f;
    }
    else if (params.density >= 50.0f)
    {
        b = (params.density - 50.0f) * 0.04f;
        c = 1.0f;
    }
    else if (params.density >= 25.0f)
        c = (params.density - 25.0f) * 0.04f;
    else
        e = params.density * 0.04f;

    left.taps.delay = PrimeLength(scale * 509.0f);
    left.longTaps.delay = PrimeLength(scale * 2039.0f);
    const float tailStart = params.reverbDelay == 0 ? 1020.0f : 9.0f;
    left.toTail.delay[0] = PrimeLength(tailStart * scale);
    right.taps.delay = PrimeLength(scale * 509.0f);
    right.longTaps.delay = PrimeLength(scale * 1297.0f);
    right.toTail.delay[0] = left.toTail.delay[0];

    allPass1.delay = PrimeLength(a * scale * 409.0f);
    allPass2.delay = PrimeLength(scale * 257.0f);
    taps1.delay[0] = PrimeLength(a * size * 3432.0f);
    allPass3.delay = PrimeLength(a * scale * 383.0f);
    allPass4.delay = PrimeLength(scale * 233.0f);
    taps2.delay[0] = PrimeLength(b * size * 3820.0f);
    allPass5.delay = PrimeLength(c * scale * 1511.0f);
    lattice1.delay = PrimeLength(b * scale * 1061.0f) - 1;
    allPass6.delay = PrimeLength(scale * 853.0f);
    allPass7.delay = PrimeLength(a * scale * 541.0f);
    taps3.delay[0] = PrimeLength(e * size * 1510.0f);
    allPass8.delay = PrimeLength(c * scale * 1657.0f);
    lattice2.delay = PrimeLength(b * scale * 1103.0f);
    allPass9.delay = PrimeLength(a * scale * 887.0f);
    allPass10.delay = PrimeLength(a * scale * 491.0f);
    taps4.delay[0] = PrimeLength(size * 1438.0f);

    const uint32_t total = taps2.delay[0] + lattice1.delay + allPass10.delay + taps3.delay[0] + taps1.delay[0]
                           + allPass9.delay + allPass4.delay + allPass5.delay + allPass2.delay + allPass7.delay
                           + lattice2.delay + taps4.delay[0] + allPass6.delay + allPass8.delay + allPass3.delay
                           + allPass1.delay;
    const float loopTime = static_cast<float>(total >> 1) / kRate;
    const float decay =
        std::sqrt(static_cast<float>(std::pow(10.0, -3.0f / (params.decayTime / loopTime)) * 0.5));
    const float level = -(decay * 0.63f - 0.9f);

    const float early = At(kReverbDiffusionGain, params.earlyDiffusion);
    const float late = At(kReverbDiffusionGain, params.lateDiffusion);
    uint32_t delay = 1;
    if (params.reflectionsDelay)
        delay = static_cast<uint32_t>(static_cast<float>(params.reflectionsDelay) * kRate * 0.001f);
    uint32_t rearDelay = 1;
    if (params.rearDelay)
        rearDelay = static_cast<uint32_t>(static_cast<float>(params.rearDelay) * kRate * 0.001f);

    const auto setSide = [&](Side& side, uint32_t position, uint32_t matrix)
    {
        side.reflectionsDelay.SetDelay(delay);
        side.taps.earlyGain = At(kReverbEarlyTapGain, position);
        side.diffuse1.SetGain(early);
        side.longTaps.earlyGain = At(kReverbLongTapGain, matrix) * -0.125f;
        side.diffuse2.SetGain(early);
        side.diffuse3.SetGain(early);
        side.toTail.gain[0] = At(kReverbTailGain, matrix) * level;
        side.toTail.gain[1] = At(kReverbRearTailGain, matrix) * level;
        side.output1.SetGain(late * 0.6f);
        side.output2.SetGain(late * 0.6f);
        side.filter.Set(params.roomFilterFreq, params.roomFilterMain, params.roomFilterHF);
        side.rearDelay.SetDelay(rearDelay);
    };
    setSide(left, params.positionLeft, params.positionMatrixLeft);
    setSide(right, params.positionRight, params.positionMatrixRight);
    left.mixGain[0] = At(kReverbCrossMixGain, params.positionRight);
    left.mixGain[1] = At(kReverbOwnMixGain, params.positionLeft);
    right.mixGain[0] = At(kReverbCrossMixGain, params.positionLeft);
    right.mixGain[1] = At(kReverbOwnMixGain, params.positionRight);

    allPass1.SetGain(late);
    allPass2.SetGain(late);
    allPass3.SetGain(late);
    allPass4.SetGain(late);
    allPass7.SetGain(late);
    allPass10.SetGain(late);
    for (Filter* filter : {&low1, &low2})
        filter->delayed = At(At(kReverbLowDelayed, params.lowEqGain), params.lowEqCutoff);
    for (Filter* filter : {&high1, &high2})
    {
        filter->direct = At(kReverbHighDirect, params.highEqCutoff);
        filter->back = At(At(kReverbHighBack, params.lowEqGain), params.lowEqCutoff);
        filter->delayed = At(At(kReverbHighDelayed, params.highEqGain), params.highEqCutoff);
    }
    for (Filter* filter : {&damp1, &damp2})
    {
        filter->direct = At(At(kReverbDampDirect, params.highEqGain), params.highEqCutoff);
        filter->back = At(kReverbDampBack, params.highEqCutoff);
    }
    decay1.delayed = decay;
    decay2.delayed = decay;
    smooth1.direct = smooth1.delayed = decay * 0.5f;
    smooth2.direct = smooth2.delayed = decay * -0.5f;

    const float reverbGain = FromDecibels(params.reverbGain);
    taps1.gain[1] = reverbGain * At(kReverbLongTapGain, params.positionMatrixLeft);
    taps2.gain[1] = reverbGain * At(kReverbLongTapGain, params.positionMatrixRight);
    taps3.gain[1] = reverbGain * (At(kReverbRearTailGain, params.positionMatrixLeft) * level * -0.125f);
    taps4.gain[1] = reverbGain * (At(kReverbRearTailGain, params.positionMatrixRight) * level * -0.125f);
    reflectionsGain = FromDecibels(params.reflectionsGain);
}

void Reverb::Process(const float* const input[2], float* const front[2],
                                               float* const rear[2])
{
    struct Work
    {
        float diffused1[kFrame];
        float diffused2[kFrame];
        float early[kFrame];
        float toTail[kFrame];
        float out[kFrame];
        float rear[kFrame];
    };
    Work work[2];
    float scratch[2][kFrame];
    Side* const sides[2] = {&left, &right};
    for (int i = 0; i < 2; ++i)
    {
        Side& side = *sides[i];
        Work& w = work[i];
        side.reflectionsDelay.Run(input[i], scratch[0]);
        side.filter.Run(scratch[0], scratch[1]);
        side.taps.Run(scratch[1], w.diffused1, w.early);
        side.diffuse1.Run(w.diffused1, w.diffused1);
        side.longTaps.Run(w.diffused1, w.diffused2, w.toTail);
        side.diffuse2.Run(w.diffused2, w.diffused2);
        side.diffuse3.Run(w.diffused2, scratch[0]);
        side.toTail.Run(scratch[0], w.out, w.rear);
    }

    const auto reflections = [&](const Side& side, const Work& own, const Side& otherSide, const Work& other,
                                 uint32_t i)
    {
        return (own.diffused2[i] * side.mixGain[1] + other.diffused1[i] * otherSide.mixGain[0] + own.early[i])
               * reflectionsGain;
    };
    for (uint32_t i = 0; i < kFrame; ++i)
    {
        const float early[2] = {reflections(left, work[0], right, work[1], i),
                                reflections(right, work[1], left, work[0], i)};
        const float mainLeft = work[0].out[i];
        const float mainRight = work[1].out[i];
        const float tapLeft = work[0].rear[i];
        const float tapRight = work[1].rear[i];
        const float startLeft = work[0].toTail[i];
        const float startRight = work[1].toTail[i];

        // Each part takes what the one before it gave for the last sample.
        const float allPassed1 = allPass1.last;
        const float allPassed2 = allPass2.last;
        const float l1 = low1.last;
        const float h1 = high1.last;
        const float d1 = damp1.last;
        const float t1 = taps1.last[0];
        const float out1 = taps1.last[1];
        const float g1 = decay1.last;
        const float allPassed3 = allPass3.last;
        const float allPassed4 = allPass4.last;
        const float l2 = low2.last;
        const float h2 = high2.last;
        const float d2 = damp2.last;
        const float t2 = taps2.last[0];
        const float out2 = taps2.last[1];
        const float g2 = decay2.last;
        const float allPassed5 = allPass5.last;
        const float x1 = lattice1.last;
        const float allPassed6 = allPass6.last;
        const float allPassed7 = allPass7.last;
        const float t3 = taps3.last[0];
        const float out3 = taps3.last[1];
        const float s1 = smooth1.last;
        const float allPassed8 = allPass8.last;
        const float x2 = lattice2.last;
        const float allPassed9 = allPass9.last;
        const float allPassed10 = allPass10.last;
        const float t4 = taps4.last[0];
        const float out4 = taps4.last[1];
        const float s2 = smooth2.last;

        allPass1.Next(mainLeft + s2 + s1);
        allPass2.Next(allPassed1);
        low1.Next(startLeft + allPassed2);
        high1.Next(l1);
        damp1.Next(h1);
        taps1.Next(d1 * 8.0f);
        decay1.Next(t1);
        allPass3.Next(s2 - s1 + mainRight);
        allPass4.Next(allPassed3);
        low2.Next(startRight + allPassed4);
        high2.Next(l2);
        damp2.Next(h2);
        taps2.Next(d2 * 8.0f);
        decay2.Next(t2);
        allPass5.Next(tapRight + g2 + g1);
        lattice1.Next(tapLeft + allPassed5);
        allPass6.Next(x1);
        allPass7.Next(tapLeft + allPassed6);
        taps3.Next(startLeft + allPassed7);
        smooth1.Next(t3);
        allPass8.Next(g2 - g1 + tapLeft);
        lattice2.Next(tapRight + allPassed8);
        allPass9.Next(x2);
        allPass10.Next(tapRight + allPassed9);
        taps4.Next(startRight + allPassed10);
        smooth2.Next(t4);

        work[0].out[i] = (early[0] + out1 + out4) * 2.0f;
        work[1].out[i] = (early[1] + out2 + out3) * 2.0f;
        work[0].rear[i] = out1;
        work[1].rear[i] = out2;
    }

    const float dry = 1.0f - wet;
    for (int side = 0; side < 2; ++side)
    {
        Work& w = work[side];
        sides[side]->output1.Run(w.out, w.out);
        sides[side]->output2.Run(w.out, w.out);
        sides[side]->rearDelay.Run(w.rear, scratch[side]);
        for (uint32_t i = 0; i < kFrame; ++i)
        {
            front[side][i] = dry * input[side][i] + wet * w.out[i];
            rear[side][i] = (wet + wet) * scratch[side][i];
        }
    }
}

// 0x82659928
void Reverb_ConvertI3DL2ToNative(const AudioReverbSettings& settings, NativeParams* native)
{
    native->positionLeft = 6;
    native->positionRight = 6;
    native->rearDelay = 5;
    native->roomSize = 100.0f;
    native->positionMatrixLeft = 27;
    native->positionMatrixRight = 27;
    native->roomFilterMain = static_cast<float>(settings.room) * 0.01f;
    native->highEqCutoff = 6;
    native->lowEqCutoff = 4;
    native->roomFilterHF = static_cast<float>(settings.roomHF) * 0.01f;
    const float logRatio = static_cast<float>(std::log10(settings.decayHFRatio));
    if (settings.decayHFRatio < 1.0f)
    {
        native->lowEqGain = 8;
        native->highEqGain = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(logRatio * 4.0f), -8, 0) + 8);
        native->decayTime = settings.decayTime;
    }
    else
    {
        native->highEqGain = 8;
        native->lowEqGain = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(logRatio * -4.0f), -8, 0) + 8);
        native->decayTime = settings.decayTime * settings.decayHFRatio;
    }
    native->reflectionsGain = static_cast<float>(settings.reflections) * 0.01f;
    float delay = settings.reflectionsDelay * 1000.0f;
    if (delay >= 300.0f)
        delay = 299.0f;
    else if (delay <= 1.0f)
        delay = 1.0f;
    native->reflectionsDelay = static_cast<uint32_t>(delay);
    native->reverbGain = static_cast<float>(settings.reverb) * 0.01f;
    delay = settings.reverbDelay * 1000.0f;
    if (delay >= 85.0f)
        delay = 84.0f;
    native->reverbDelay = static_cast<uint32_t>(delay);
    native->lateDiffusion = static_cast<uint32_t>(settings.diffusion * 0.15f);
    native->earlyDiffusion = native->lateDiffusion;
    native->density = settings.density;
    native->roomFilterFreq = settings.hfReference;
}

// The effect XAudio's voices see. New parameters wait here for the next frame.
class ReverbEffect final : public XAudioOutputEffect // 0x82163048
{
public:
    explicit ReverbEffect(void* owner) : context(owner) {}

    int32_t AddRef() override { return ++references; }
    int32_t Release() override { return --references; }

    int32_t GetInfo(XAudioEffectInfo* info) override
    {
        info->flags = kEffectToOutput;
        info->tailFrames = static_cast<uint16_t>(kReverbTail);
        return audio::kOk;
    }

    // 0x82650188
    int32_t GetParam(uint8_t index, uint32_t, XAudioEffectParam* value) override
    {
        if (index == 2)
        {
            audio::MixerLock lock;
            value->value[0] = reverb.wet;
            return audio::kOk;
        }
        if (index != 3)
            return audio::kInvalidArg;
        audio::MixerLock lock;
        const double frameTime = static_cast<double>(frames) * (256.0 / 48000.0);
        value->value[0] = 0.0f;
        if (frames)
            value->value[0] = static_cast<float>(
                static_cast<double>(ticks) / static_cast<double>(platform::QueryFrequency()) / frameTime);
        ticks = 0;
        frames = 0;
        return audio::kOk;
    }

    // 0x826503A0
    int32_t SetParam(uint8_t index, uint32_t, const float* value) override
    {
        if (index >= 3 || !value)
            return audio::kInvalidArg;
        if (index == 2)
        {
            audio::MixerLock lock;
            newWet = *value;
            hasWet = true;
            return audio::kOk;
        }
        const void* buffer = reinterpret_cast<const XAudioEffectParam*>(value)->data.buffer;
        if (index == 1)
        {
            audio::MixerLock lock;
            std::memcpy(&newSettings, buffer, sizeof(newSettings));
            hasSettings = true;
            return audio::kOk;
        }

        PackedParams packed;
        std::memcpy(&packed, buffer, sizeof(packed));
        NativeParams params;
        params.reflectionsDelay = packed.reflectionsDelay;
        params.reverbDelay = packed.reverbDelay;
        params.positionLeft = packed.positionLeft;
        params.positionRight = packed.positionRight;
        params.positionMatrixLeft = packed.positionMatrixLeft;
        params.positionMatrixRight = packed.positionMatrixRight;
        params.earlyDiffusion = packed.earlyDiffusion;
        params.lateDiffusion = packed.lateDiffusion;
        params.lowEqGain = packed.lowEqGain;
        params.lowEqCutoff = packed.lowEqCutoff;
        params.highEqGain = packed.highEqGain;
        params.highEqCutoff = packed.highEqCutoff;
        params.rearDelay = packed.rearDelay;
        params.roomFilterFreq = packed.roomFilterFreq;
        params.roomFilterMain = packed.roomFilterMain;
        params.roomFilterHF = packed.roomFilterHF;
        params.reflectionsGain = packed.reflectionsGain;
        params.reverbGain = packed.reverbGain;
        params.decayTime = packed.decayTime;
        params.density = packed.density * 100.0f;
        params.roomSize = packed.roomSize * 3.2808399f;
        audio::MixerLock lock;
        newParams = params;
        hasParams = true;
        return audio::kOk;
    }

    int32_t GetContext(void** out) override
    {
        *out = context;
        return audio::kOk;
    }

    int32_t Process(void*) override { return audio::kUnexpected; }

    // 0x82650758. The centre and LFE channels stay silent.
    int32_t ProcessTo(const XAudioEffectBuffer& input, XAudioEffectBuffer* output) override
    {
        output->channelCount = audio::kMaxChannels;
        std::memset(output->samples, 0, audio::kMaxChannels * kFrame * sizeof(float));
        if (input.channelCount == 0)
            return audio::kOk;
        if (input.channelCount >= 3)
            return audio::kInvalidArg;
        const int64_t start = platform::QueryCounter();
        const float* const in[2] = {input.samples, input.channelCount == 1 ? input.samples : input.samples + kFrame};
        float* const front[2] = {output->samples, output->samples + kFrame};
        float* const rear[2] = {output->samples + 4 * kFrame, output->samples + 5 * kFrame};
        UpdateAndProcess(in, front, rear);
        ticks += platform::QueryCounter() - start;
        ++frames;
        return audio::kOk;
    }

private:
    // 0x8264FE40
    void UpdateAndProcess(const float* const in[2], float* const front[2], float* const rear[2])
    {
        if (hasWet)
            reverb.wet = newWet;
        if (hasParams)
            reverb.Reverb_SetNativeParams(newParams);
        else if (hasSettings)
        {
            NativeParams params;
            Reverb_ConvertI3DL2ToNative(newSettings, &params);
            reverb.Reverb_SetNativeParams(params);
        }
        hasWet = false;
        hasParams = false;
        hasSettings = false;
        reverb.Process(in, front, rear);
    }

    int32_t references = 1;
    void* context;
    float newWet = 1.0f;
    bool hasWet = false;
    bool hasParams = false;
    bool hasSettings = false;
    NativeParams newParams;
    AudioReverbSettings newSettings = {};
    int64_t ticks = 0;
    int64_t frames = 0;
    Reverb reverb;
};
} // namespace

// 0x8264FD28. 309936 on the Xbox.
int32_t ReverbEffect_GetSize(void*, uint32_t* size)
{
    *size = static_cast<uint32_t>(sizeof(ReverbEffect));
    return audio::kOk;
}

// 0x8264FD40
int32_t ReverbEffect_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect)
{
    void* memory = allocator->Allocate(sizeof(ReverbEffect));
    if (!memory)
        return audio::kOutOfMemory;
    *effect = static_cast<XAudioEffect*>(new (memory) ReverbEffect(info->context));
    return audio::kOk;
}
