#include <android/log.h>
#include <jni.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace {

constexpr const char* kTag = "CarrotPurifiers";

struct InsnPatch {
    uint64_t offset;
    uint32_t expected;
    uint32_t replacement;
};

// All 38 threshold checks across the 17 prop-counter sites in libgame.so (v5.2.8, arm64-v8a):
// - 100 (0x64) -> 1000 (0x3e8)
// - 99  (0x63) -> 999  (0x3e7)
// - 89  (0x59) -> 989  (0x3dd)  [range check: count - 10 <= 989 => 10..999]
// - 88  (0x58) -> 988  (0x3dc)  [range check: count - 11 <= 988 => 11..999]
constexpr InsnPatch kCmpPatches[] = {
    // In-game bottom toolbar init (5 props)
    {0x220150, 0xf101935fu, 0xf10fa35fu},
    {0x220374, 0xf101653fu, 0xf10f753fu},
    {0x22062c, 0xf101933fu, 0xf10fa33fu},
    {0x220850, 0xf101653fu, 0xf10f753fu},
    {0x220b08, 0xf101931fu, 0xf10fa31fu},
    {0x220d28, 0xf101653fu, 0xf10f753fu},
    {0x220eec, 0xf101935fu, 0xf10fa35fu},
    {0x22111c, 0xf101935fu, 0xf10fa35fu},
    {0x221394, 0xf101653fu, 0xf10f753fu},
    {0x2214d4, 0xf101653fu, 0xf10f753fu},
    // In-game toolbar updates
    {0x228f40, 0x7101935fu, 0x710fa35fu},
    {0x229014, 0x7101651fu, 0x710f751fu},
    {0x2290e4, 0x7101653fu, 0x710f753fu},
    {0x23614c, 0xf101911fu, 0xf10fa11fu},
    // Shop / magic props init (5 props)
    {0x366954, 0xf101901fu, 0xf10fa01fu},
    {0x366b4c, 0xf101653fu, 0xf10f753fu},
    {0x366c64, 0xf101901fu, 0xf10fa01fu},
    {0x366f70, 0xf101901fu, 0xf10fa01fu},
    {0x36727c, 0xf101901fu, 0xf10fa01fu},
    {0x367588, 0xf101901fu, 0xf10fa01fu},
    // Shop / magic props updates (5 paths)
    {0x36ca8c, 0xf101937fu, 0xf10fa37fu},
    {0x36ca94, 0xf1018f9fu, 0xf10f9f9fu},
    {0x36cae0, 0xf1018f9fu, 0xf10f9f9fu},
    {0x36cc74, 0xf1018f7fu, 0xf10f9f7fu},
    {0x36d2f8, 0xf1018f3fu, 0xf10f9f3fu},
    {0x36d300, 0xf101939fu, 0xf10fa39fu},
    {0x36d350, 0xf1018f3fu, 0xf10f9f3fu},
    {0x36d4e4, 0xf1018f9fu, 0xf10f9f9fu},
    {0x36da14, 0xf1018effu, 0xf10f9effu},
    {0x36da1c, 0xf101929fu, 0xf10fa29fu},
    {0x36da6c, 0xf1018effu, 0xf10f9effu},
    {0x36dc04, 0xf1018e9fu, 0xf10f9e9fu},
    {0x3710c4, 0xf101611fu, 0xf10f711fu},
    {0x3710cc, 0xf10192dfu, 0xf10fa2dfu},
    {0x372560, 0xf10192bfu, 0xf10fa2bfu},
    {0x372568, 0xf1018f1fu, 0xf10f9f1fu},
    {0x3725b8, 0xf1018f1fu, 0xf10f9f1fu},
    {0x372764, 0xf1018ebfu, 0xf10f9ebfu},
};

// Exact return offsets after `bl CCLabelAtlas::create` at all 17 prop-counter sites.
constexpr uint64_t kPropLabelCreateRetOffsets[] = {
    0x22032c, 0x220808, 0x220ce0, 0x22134c, 0x22148c,
    0x22909c, 0x236564,
    0x366b04, 0x366e14, 0x367120, 0x36742c, 0x36773c,
    0x36cc1c, 0x36d48c, 0x36dba8, 0x371490, 0x3726f4,
};

constexpr uint64_t kOffCreateSpriteFrameName = 0x45afa8;
constexpr uint64_t kOffCreateLabelAtlas = 0x428144;
constexpr uint64_t kOffCreateLabelTtf = 0x42f518;
constexpr uint64_t kOffLabelTtfEnableStroke = 0x43042c;

constexpr uint64_t kOffLabelAtlasVtable = 0xb00540;
constexpr uint64_t kVtableOffDtorComplete = 0x008;
constexpr uint64_t kVtableOffDtorDeleting = 0x010;
constexpr uint64_t kVtableOffSetScale = 0x080;
constexpr uint64_t kVtableOffSetPosition = 0x090;
constexpr uint64_t kVtableOffGetContentSize = 0x110;
constexpr uint64_t kVtableOffSetString = 0x3c8;
constexpr uint64_t kVtableOffGetString = 0x3d0;

constexpr uint64_t kOffLabelAtlasDtorComplete = 0x428bc0;
constexpr uint64_t kOffLabelAtlasDtorDeleting = 0x428c30;
constexpr uint64_t kOffNodeSetScale = 0x41454c;
constexpr uint64_t kOffNodeSetScaleX = 0x414568;
constexpr uint64_t kOffNodeSetScaleY = 0x414584;
constexpr uint64_t kOffNodeSetPosition = 0x4145a0;
constexpr uint64_t kOffNodeGetContentSize = 0x4147f8;
constexpr uint64_t kOffLabelAtlasSetString = 0x428aa0;
constexpr uint64_t kOffLabelAtlasGetString = 0x428b88;

constexpr uint32_t kExpectedSpriteFramePrologue[4] = {
    0xf81e0ff3u, 0xa9017bfdu, 0x910043fdu, 0xaa0003f3u,
};
constexpr uint32_t kExpectedLabelAtlasPrologue[4] = {
    0xa9bc5ff8u, 0xa90157f6u, 0xa9024ff4u, 0xa9037bfdu,
};

// 2-digit numbers use uniform 0.65 scale.
// For 3-digit numbers (100..999), preserve near-full height (0.60) with modest horizontal
// condensation (0.54) and compensate for bottom-left (0, 0) anchor so digits stay centered.
constexpr float kTwoDigitScale = 0.65f;
constexpr float kThreeDigitScaleX = 0.54f;
constexpr float kThreeDigitScaleY = 0.60f;

struct CCPoint {
    float x;
    float y;
};

struct CCSize {
    float width;
    float height;
};

struct ccColor3B {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

struct PropLabelState {
    CCPoint basePos{0.0f, 0.0f};
    bool hasBasePos = false;
    bool isThreeDigit = false;
};

using FnCreateSpriteFrameName = void* (*)(const char* name);
using FnCreateLabelAtlas = void* (*)(const char* str, const char* charMap,
                                     unsigned int itemW, unsigned int itemH,
                                     unsigned int startChar);
using FnCreateLabelTtf = void* (*)(const char* str, const char* fontName, float fontSize);
using FnEnableStroke = void (*)(void* label, const ccColor3B* color, float strokeSize, bool update);
using FnSetScale = void (*)(void* node, float scale);
using FnSetPosition = void (*)(void* node, const CCPoint* pos);
using FnGetContentSize = const CCSize& (*)(void* node);
using FnSetString = void (*)(void* label, const char* str);
using FnGetString = const char* (*)(void* label);
using FnDtor = void (*)(void* label);

std::atomic<bool> g_installed{false};
uintptr_t g_libgameBase = 0;

FnCreateSpriteFrameName g_origCreateSpriteFrameName = nullptr;
FnCreateLabelAtlas g_origCreateLabelAtlas = nullptr;
FnCreateLabelTtf g_createLabelTtf = nullptr;
FnEnableStroke g_enableStroke = nullptr;

FnSetScale g_origNodeSetScale = nullptr;
FnSetScale g_nodeSetScaleX = nullptr;
FnSetScale g_nodeSetScaleY = nullptr;
FnSetPosition g_origNodeSetPosition = nullptr;
FnGetContentSize g_nodeGetContentSize = nullptr;
FnSetString g_origLabelAtlasSetString = nullptr;
FnGetString g_origLabelAtlasGetString = nullptr;
FnDtor g_origLabelAtlasDtorComplete = nullptr;
FnDtor g_origLabelAtlasDtorDeleting = nullptr;

std::mutex g_propLabelsMutex;
std::unordered_map<void*, PropLabelState> g_propLabels;

uintptr_t findLibGameBase() {
    uintptr_t base = 0;
    dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* data) -> int {
            if (info->dlpi_name && std::strstr(info->dlpi_name, "libgame.so") != nullptr) {
                *reinterpret_cast<uintptr_t*>(data) = static_cast<uintptr_t>(info->dlpi_addr);
                return 1;
            }
            return 0;
        },
        &base);
    return base;
}

bool isPropLabelCreateCallsite(uintptr_t retOffset) {
    for (uint64_t expected : kPropLabelCreateRetOffsets) {
        if (retOffset == expected) {
            return true;
        }
    }
    return false;
}

void untrackPropLabel(void* label) {
    std::lock_guard<std::mutex> lock(g_propLabelsMutex);
    g_propLabels.erase(label);
}

CCPoint computeThreeDigitPos(void* label, const CCPoint& basePos) {
    const CCSize& sz = g_nodeGetContentSize(label);
    // basePos centers a 2-digit label at scale 0.65 (width = (2/3) * sz.width * 0.65,
    // height = sz.height * 0.65) with bottom-left (0, 0) anchor.
    // Compensate X so the wider 3-digit box keeps the same horizontal center, and lift Y
    // slightly to match the badge vertical center.
    const float refTwoDigitW = sz.width * (2.0f / 3.0f) * kTwoDigitScale;
    const float threeDigitW = sz.width * kThreeDigitScaleX;
    const float dx = -(threeDigitW - refTwoDigitW) * 0.5f;
    const float dy = sz.height * ((kTwoDigitScale - kThreeDigitScaleY) * 0.5f + 0.03f);
    return CCPoint{basePos.x + dx, basePos.y + dy};
}

bool setPageProt(uintptr_t addr, size_t len, int prot) {
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) {
        return false;
    }
    const uintptr_t pageStart = addr & ~static_cast<uintptr_t>(pageSize - 1);
    const uintptr_t pageEnd =
        (addr + len + static_cast<uintptr_t>(pageSize - 1)) & ~static_cast<uintptr_t>(pageSize - 1);
    return mprotect(reinterpret_cast<void*>(pageStart), pageEnd - pageStart, prot) == 0;
}

void writeAbsJump(void* dst, void* target) {
    // LDR X16, #8; BR X16; .quad target
    auto* words = reinterpret_cast<uint32_t*>(dst);
    words[0] = 0x58000050u;
    words[1] = 0xd61f0200u;
    auto addr = reinterpret_cast<uint64_t>(target);
    std::memcpy(words + 2, &addr, sizeof(addr));
}

bool installInlineHook16(uintptr_t targetAddr, void* replacement, void* trampolineSlot,
                         void** origOut) {
    std::memcpy(trampolineSlot, reinterpret_cast<const void*>(targetAddr), 16);
    writeAbsJump(reinterpret_cast<uint8_t*>(trampolineSlot) + 16,
                 reinterpret_cast<void*>(targetAddr + 16));
    __builtin___clear_cache(reinterpret_cast<char*>(trampolineSlot),
                            reinterpret_cast<char*>(trampolineSlot) + 32);

    if (!setPageProt(targetAddr, 16, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        return false;
    }
    writeAbsJump(reinterpret_cast<void*>(targetAddr), replacement);
    __builtin___clear_cache(reinterpret_cast<char*>(targetAddr),
                            reinterpret_cast<char*>(targetAddr) + 16);
    setPageProt(targetAddr, 16, PROT_READ | PROT_EXEC);

    *origOut = trampolineSlot;
    return true;
}

void* hookCreateLabelAtlas(const char* str, const char* charMap, unsigned int itemW,
                           unsigned int itemH, unsigned int startChar) {
    const auto retAddr = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    const uintptr_t retOff = (retAddr >= g_libgameBase) ? (retAddr - g_libgameBase) : 0;
    void* label = g_origCreateLabelAtlas(str, charMap, itemW, itemH, startChar);
    if (label != nullptr && isPropLabelCreateCallsite(retOff)) {
        std::lock_guard<std::mutex> lock(g_propLabelsMutex);
        g_propLabels[label] = PropLabelState{};
    }
    return label;
}

void hookLabelAtlasSetString(void* self, const char* str) {
    g_origLabelAtlasSetString(self, str);
    if (str == nullptr) {
        return;
    }

    const size_t len = std::strlen(str);
    const bool nowThreeDigit = (len >= 3);

    PropLabelState state;
    {
        std::lock_guard<std::mutex> lock(g_propLabelsMutex);
        auto it = g_propLabels.find(self);
        if (it == g_propLabels.end()) {
            return;
        }
        it->second.isThreeDigit = nowThreeDigit;
        state = it->second;
    }

    if (nowThreeDigit) {
        g_nodeSetScaleX(self, kThreeDigitScaleX);
        g_nodeSetScaleY(self, kThreeDigitScaleY);
        if (state.hasBasePos) {
            CCPoint adjusted = computeThreeDigitPos(self, state.basePos);
            g_origNodeSetPosition(self, &adjusted);
        }
    } else if (len == 2) {
        g_origNodeSetScale(self, kTwoDigitScale);
        if (state.hasBasePos) {
            g_origNodeSetPosition(self, &state.basePos);
        }
    } else if (state.hasBasePos) {
        g_origNodeSetPosition(self, &state.basePos);
    }
}

void hookLabelAtlasSetPosition(void* self, const CCPoint* pos) {
    if (pos == nullptr) {
        g_origNodeSetPosition(self, pos);
        return;
    }

    bool isThreeDigit = false;
    {
        std::lock_guard<std::mutex> lock(g_propLabelsMutex);
        auto it = g_propLabels.find(self);
        if (it == g_propLabels.end()) {
            g_origNodeSetPosition(self, pos);
            return;
        }
        it->second.basePos = *pos;
        it->second.hasBasePos = true;
        isThreeDigit = it->second.isThreeDigit;
    }

    if (isThreeDigit) {
        CCPoint adjusted = computeThreeDigitPos(self, *pos);
        g_origNodeSetPosition(self, &adjusted);
    } else {
        g_origNodeSetPosition(self, pos);
    }
}

void hookLabelAtlasSetScale(void* self, float scale) {
    PropLabelState state;
    bool tracked = false;
    {
        std::lock_guard<std::mutex> lock(g_propLabelsMutex);
        auto it = g_propLabels.find(self);
        if (it != g_propLabels.end()) {
            tracked = true;
            state = it->second;
        }
    }

    if (tracked) {
        const char* cur = g_origLabelAtlasGetString(self);
        const bool isThreeDigit = state.isThreeDigit || (cur != nullptr && std::strlen(cur) >= 3);
        if (isThreeDigit && std::fabs(scale - kTwoDigitScale) < 0.03f) {
            g_nodeSetScaleX(self, kThreeDigitScaleX);
            g_nodeSetScaleY(self, kThreeDigitScaleY);
            if (state.hasBasePos) {
                CCPoint adjusted = computeThreeDigitPos(self, state.basePos);
                g_origNodeSetPosition(self, &adjusted);
            }
            return;
        }
    }
    g_origNodeSetScale(self, scale);
}

void hookLabelAtlasDtorComplete(void* self) {
    untrackPropLabel(self);
    g_origLabelAtlasDtorComplete(self);
}

void hookLabelAtlasDtorDeleting(void* self) {
    untrackPropLabel(self);
    g_origLabelAtlasDtorDeleting(self);
}

void* hookCreateSpriteFrameName(const char* name) {
    if (name != nullptr && std::strcmp(name, "BarCounter03.png") == 0) {
        void* origSprite = g_origCreateSpriteFrameName(name);
        float badgeW = 32.0f;
        float badgeH = 32.0f;
        if (origSprite != nullptr) {
            auto** vtable = *reinterpret_cast<void***>(origSprite);
            auto getContentSize =
                reinterpret_cast<FnGetContentSize>(vtable[kVtableOffGetContentSize / sizeof(void*)]);
            const CCSize& sz = getContentSize(origSprite);
            if (sz.width > 4.0f && sz.height > 4.0f) {
                badgeW = sz.width;
                badgeH = sz.height;
            }
        }

        const float fontSize = badgeH * 0.45f;
        void* label = g_createLabelTtf("1k+", "sans-serif-black", fontSize);
        if (label != nullptr) {
            const ccColor3B strokeColor{72, 32, 0};
            g_enableStroke(label, &strokeColor, badgeH * 0.05f, true);

            auto** vtable = *reinterpret_cast<void***>(label);
            auto getContentSize =
                reinterpret_cast<FnGetContentSize>(vtable[kVtableOffGetContentSize / sizeof(void*)]);
            const CCSize& labelSz = getContentSize(label);
            const float maxWidth = badgeW * 0.88f;
            if (labelSz.width > maxWidth && labelSz.width > 0.1f) {
                auto setScale =
                    reinterpret_cast<FnSetScale>(vtable[kVtableOffSetScale / sizeof(void*)]);
                setScale(label, maxWidth / labelSz.width);
            }
            return label;
        }
        return origSprite;
    }
    return g_origCreateSpriteFrameName(name);
}

bool verifyAllTargets(uintptr_t base) {
    for (const auto& p : kCmpPatches) {
        const uint32_t actual = *reinterpret_cast<const uint32_t*>(base + p.offset);
        if (actual != p.expected) {
            __android_log_print(ANDROID_LOG_ERROR, kTag,
                                "CMP mismatch at +0x%llx: expected=0x%08x actual=0x%08x",
                                static_cast<unsigned long long>(p.offset), p.expected, actual);
            return false;
        }
    }

    const auto* spPrologue = reinterpret_cast<const uint32_t*>(base + kOffCreateSpriteFrameName);
    for (int i = 0; i < 4; ++i) {
        if (spPrologue[i] != kExpectedSpriteFramePrologue[i]) {
            __android_log_print(ANDROID_LOG_ERROR, kTag,
                                "CCSprite::createWithSpriteFrameName prologue mismatch at [%d]", i);
            return false;
        }
    }

    const auto* laPrologue = reinterpret_cast<const uint32_t*>(base + kOffCreateLabelAtlas);
    for (int i = 0; i < 4; ++i) {
        if (laPrologue[i] != kExpectedLabelAtlasPrologue[i]) {
            __android_log_print(ANDROID_LOG_ERROR, kTag,
                                "CCLabelAtlas::create prologue mismatch at [%d]", i);
            return false;
        }
    }

    auto** vtable = reinterpret_cast<void**>(base + kOffLabelAtlasVtable);
    const auto checkSlot = [&](uint64_t slotOff, uint64_t expectedFnOff) -> bool {
        const auto actual = reinterpret_cast<uintptr_t>(vtable[slotOff / sizeof(void*)]);
        const uintptr_t expected = base + expectedFnOff;
        if (actual != expected) {
            __android_log_print(ANDROID_LOG_ERROR, kTag,
                                "CCLabelAtlas vtable +0x%llx mismatch: expected=0x%lx actual=0x%lx",
                                static_cast<unsigned long long>(slotOff),
                                static_cast<unsigned long>(expected),
                                static_cast<unsigned long>(actual));
            return false;
        }
        return true;
    };

    return checkSlot(kVtableOffDtorComplete, kOffLabelAtlasDtorComplete) &&
           checkSlot(kVtableOffDtorDeleting, kOffLabelAtlasDtorDeleting) &&
           checkSlot(kVtableOffSetScale, kOffNodeSetScale) &&
           checkSlot(kVtableOffSetPosition, kOffNodeSetPosition) &&
           checkSlot(kVtableOffGetContentSize, kOffNodeGetContentSize) &&
           checkSlot(kVtableOffSetString, kOffLabelAtlasSetString) &&
           checkSlot(kVtableOffGetString, kOffLabelAtlasGetString);
}

bool installAllPatches() {
    if (g_installed.load(std::memory_order_acquire)) {
        return true;
    }

    const uintptr_t base = findLibGameBase();
    if (base == 0) {
        return false;
    }

    if (!verifyAllTargets(base)) {
        __android_log_print(ANDROID_LOG_WARN, kTag,
                            "libgame.so signature mismatch; skipping prop count patch");
        return false;
    }

    bool expected = false;
    if (!g_installed.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return true;
    }

    g_libgameBase = base;
    g_createLabelTtf = reinterpret_cast<FnCreateLabelTtf>(base + kOffCreateLabelTtf);
    g_enableStroke = reinterpret_cast<FnEnableStroke>(base + kOffLabelTtfEnableStroke);
    g_nodeSetScaleX = reinterpret_cast<FnSetScale>(base + kOffNodeSetScaleX);
    g_nodeSetScaleY = reinterpret_cast<FnSetScale>(base + kOffNodeSetScaleY);
    g_nodeGetContentSize = reinterpret_cast<FnGetContentSize>(base + kOffNodeGetContentSize);

    // 1. Patch all 38 threshold CMP instructions in-place.
    for (const auto& p : kCmpPatches) {
        const uintptr_t addr = base + p.offset;
        if (!setPageProt(addr, sizeof(uint32_t), PROT_READ | PROT_WRITE | PROT_EXEC)) {
            __android_log_print(ANDROID_LOG_ERROR, kTag, "mprotect failed at +0x%llx",
                                static_cast<unsigned long long>(p.offset));
            return false;
        }
        *reinterpret_cast<uint32_t*>(addr) = p.replacement;
        __builtin___clear_cache(reinterpret_cast<char*>(addr),
                                reinterpret_cast<char*>(addr) + sizeof(uint32_t));
        setPageProt(addr, sizeof(uint32_t), PROT_READ | PROT_EXEC);
    }

    // 2. Patch CCLabelAtlas vtable slots for 3-digit scaling, centering & pointer cleanup.
    auto** vtable = reinterpret_cast<void**>(base + kOffLabelAtlasVtable);
    g_origLabelAtlasDtorComplete =
        reinterpret_cast<FnDtor>(vtable[kVtableOffDtorComplete / sizeof(void*)]);
    g_origLabelAtlasDtorDeleting =
        reinterpret_cast<FnDtor>(vtable[kVtableOffDtorDeleting / sizeof(void*)]);
    g_origNodeSetScale = reinterpret_cast<FnSetScale>(vtable[kVtableOffSetScale / sizeof(void*)]);
    g_origNodeSetPosition =
        reinterpret_cast<FnSetPosition>(vtable[kVtableOffSetPosition / sizeof(void*)]);
    g_origLabelAtlasSetString =
        reinterpret_cast<FnSetString>(vtable[kVtableOffSetString / sizeof(void*)]);
    g_origLabelAtlasGetString =
        reinterpret_cast<FnGetString>(vtable[kVtableOffGetString / sizeof(void*)]);

    if (setPageProt(base + kOffLabelAtlasVtable, 0x400, PROT_READ | PROT_WRITE)) {
        vtable[kVtableOffDtorComplete / sizeof(void*)] =
            reinterpret_cast<void*>(&hookLabelAtlasDtorComplete);
        vtable[kVtableOffDtorDeleting / sizeof(void*)] =
            reinterpret_cast<void*>(&hookLabelAtlasDtorDeleting);
        vtable[kVtableOffSetScale / sizeof(void*)] =
            reinterpret_cast<void*>(&hookLabelAtlasSetScale);
        vtable[kVtableOffSetPosition / sizeof(void*)] =
            reinterpret_cast<void*>(&hookLabelAtlasSetPosition);
        vtable[kVtableOffSetString / sizeof(void*)] =
            reinterpret_cast<void*>(&hookLabelAtlasSetString);
        setPageProt(base + kOffLabelAtlasVtable, 0x400, PROT_READ);
    } else {
        __android_log_print(ANDROID_LOG_WARN, kTag,
                            "Failed to mprotect CCLabelAtlas vtable; 3-digit layout disabled");
    }

    // 3. Allocate RWX trampoline page and hook CCLabelAtlas::create + CCSprite::createWithSpriteFrameName.
    void* trampPage = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (trampPage == MAP_FAILED) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "mmap failed for trampoline page");
        return false;
    }

    auto* trampBytes = reinterpret_cast<uint8_t*>(trampPage);
    void* origCreateAtlas = nullptr;
    void* origCreateSprite = nullptr;

    g_origCreateLabelAtlas = reinterpret_cast<FnCreateLabelAtlas>(trampBytes);
    g_origCreateSpriteFrameName = reinterpret_cast<FnCreateSpriteFrameName>(trampBytes + 64);
    std::atomic_thread_fence(std::memory_order_release);

    if (!installInlineHook16(base + kOffCreateLabelAtlas,
                             reinterpret_cast<void*>(&hookCreateLabelAtlas), trampBytes,
                             &origCreateAtlas) ||
        !installInlineHook16(base + kOffCreateSpriteFrameName,
                             reinterpret_cast<void*>(&hookCreateSpriteFrameName), trampBytes + 64,
                             &origCreateSprite)) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "Failed to install inline hooks");
        return false;
    }

    __android_log_print(ANDROID_LOG_INFO, kTag,
                        "Installed prop count patches (base=0x%lx, 38 CMP + 3-digit layout + 1k+)",
                        static_cast<unsigned long>(base));
    return true;
}

}  // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_com_lrfp_carrots_Carrot2PropCountHook_nativeInstall(JNIEnv*, jclass) {
    return installAllPatches() ? JNI_TRUE : JNI_FALSE;
}
