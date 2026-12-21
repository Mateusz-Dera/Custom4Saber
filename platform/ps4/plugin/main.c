// Custom4Saber: GoldHEN plugin for Beat Saber on PS4 (CUSA12878 v02.04, Unity 2022.3.33f1).
// The PS4 build compiles the custom level loader out; this plugin supplies the missing glue:
//   1. SinglePlayerLevelSelectionFlowCoordinator.get_enableCustomLevels -> true (code patch)
//   2. Task.FromResult<BeatmapLevelsRepository>(null) (the inlined ReloadCustomLevelPackCollectionAsync)
//      -> repository with one "Custom Levels" pack built from /data/BeatSaberCustomSongs/CustomLevels
//   3. BeatmapLevelLoader.LoadBeatmapLevelDataFromAssetBundle -> FileSystemBeatmapLevelData for our levels
//   4. BeatmapLevelLoader.CheckBeatmapLevelDataFromAssetBundleExistsAsync -> true for our levels
//   5. BeatmapLevelsEntitlementModel.GetLevelEntitlementStatusAsync -> our IDs added to _alwaysOwnedBeatmapLevelIds
// and its own code for what the PC mods Mapping Extensions, Noodle Extensions and Chroma do (customdata.c).
// Every hook target is checked byte by byte first; with another game version nothing is patched.

#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <Common.h>
#include <GoldHEN.h>
#include "HDE64.h"
#include <orbis/libkernel.h>
#include <orbis/UserService.h>

#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))
#define attr_public __attribute__((visibility("default")))

attr_public const char *g_pluginName = "custom4saber";
attr_public const char *g_pluginDesc = "Custom songs for Beat Saber 2.04";
attr_public const char *g_pluginAuth = "Custom4Saber";
attr_public uint32_t g_pluginVersion = 0x00000200;

#define LOG_PATH     "/data/BeatSaberCustomSongs/custom4saber.log"
#define LOG_FLAG     "/data/BeatSaberCustomSongs/log"  // the log is written only when this file exists (checked at load)
int32_t sceSystemServiceLoadExec(const char *path, const char *args[]);
int sceKernelUnlink(const char *path);
#define LEVELS_DIR   "/data/BeatSaberCustomSongs/CustomLevels"
#define LEVEL_PREFIX "custom_level_"
#define MODULE_NAME  "Il2CppUserAssemblies"

#define K_O_RDONLY    0x0000
#define K_O_WRONLY    0x0001
#define K_O_APPEND    0x0008
#define K_O_CREAT     0x0200
#define K_O_DIRECTORY 0x20000

// ---------------------------------------------------------------- logging

static int g_logfd = -1;
static OrbisPthreadMutex g_logmtx;
static int g_logmtx_ok;

static void slog(const char *fmt, ...) {
    if (g_logfd < 0) return;  // the log is off unless the flag file LOG_FLAG exists
    char buf[1024];
    uint64_t t = sceKernelGetProcessTime();
    int n = snprintf(buf, sizeof(buf), "[%4llu.%06llu] ", (unsigned long long)(t / 1000000),
                     (unsigned long long)(t % 1000000));
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof(buf) - n - 2, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    n += m;
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    buf[n] = 0;
    if (g_logmtx_ok) scePthreadMutexLock(&g_logmtx);
    if (g_logfd >= 0) {
        sceKernelWrite(g_logfd, buf, n);
        sceKernelFsync(g_logfd);
    }
    if (g_logmtx_ok) scePthreadMutexUnlock(&g_logmtx);
}

static void hexbytes(char *out, const uint8_t *p, int n) {
    for (int i = 0; i < n; i++) sprintf(out + i * 3, "%02x ", p[i]);
    out[n * 3] = 0;
}

// ---------------------------------------------------------------- IL2CPP API

typedef void Il2CppDomain, Il2CppAssembly, Il2CppImage, Il2CppClass, Il2CppType, Il2CppObject, Il2CppString,
    Il2CppThread, Il2CppArray, FieldInfo, MethodInfo;

static Il2CppDomain *(*p_domain_get)(void);
static const Il2CppAssembly **(*p_domain_get_assemblies)(const Il2CppDomain *, size_t *);
static const Il2CppImage *(*p_assembly_get_image)(const Il2CppAssembly *);
static const char *(*p_image_get_name)(const Il2CppImage *);
static Il2CppClass *(*p_class_from_name)(const Il2CppImage *, const char *, const char *);
static const MethodInfo *(*p_class_get_method_from_name)(Il2CppClass *, const char *, int);
static FieldInfo *(*p_class_get_field_from_name)(Il2CppClass *, const char *);
static size_t (*p_field_get_offset)(FieldInfo *);
static const Il2CppType *(*p_field_get_type)(FieldInfo *);
static void (*p_field_static_set_value)(FieldInfo *, void *);
static void (*p_field_static_get_value)(FieldInfo *, void *);
static Il2CppClass *(*p_class_from_type)(const Il2CppType *);
static const char *(*p_class_get_name)(Il2CppClass *);
static Il2CppObject *(*p_object_new)(Il2CppClass *);
static Il2CppString *(*p_string_new)(const char *);
static Il2CppArray *(*p_array_new)(Il2CppClass *, uintptr_t);
static Il2CppObject *(*p_runtime_invoke)(const MethodInfo *, void *, void **, Il2CppObject **);
static const Il2CppType *(*p_class_get_type)(Il2CppClass *);
static Il2CppObject *(*p_type_get_object)(const Il2CppType *);
static Il2CppThread *(*p_thread_attach)(Il2CppDomain *);
static void (*p_thread_detach)(Il2CppThread *);
static Il2CppClass *(*p_object_get_class)(void *);
static uint32_t (*p_gchandle_new)(Il2CppObject *, bool);
static void (*p_gchandle_free)(uint32_t);
static const Il2CppImage *(*p_get_corlib)(void);
static const MethodInfo *(*p_class_get_methods)(Il2CppClass *, void **);
static const char *(*p_method_get_name)(const MethodInfo *);
static uint32_t (*p_method_get_param_count)(const MethodInfo *);
static uint32_t (*p_method_get_flags)(const MethodInfo *, uint32_t *);
static Il2CppClass *(*p_class_get_nested_types)(Il2CppClass *, void **);
static Il2CppObject *(*p_method_get_object)(const MethodInfo *, Il2CppClass *);

struct api_ent { const char *name; void **fn; };
#define API(var, sym) { sym, (void **)&var }
static struct api_ent g_api[] = {
    API(p_domain_get, "il2cpp_domain_get"),
    API(p_domain_get_assemblies, "il2cpp_domain_get_assemblies"),
    API(p_assembly_get_image, "il2cpp_assembly_get_image"),
    API(p_image_get_name, "il2cpp_image_get_name"),
    API(p_class_from_name, "il2cpp_class_from_name"),
    API(p_class_get_method_from_name, "il2cpp_class_get_method_from_name"),
    API(p_class_get_field_from_name, "il2cpp_class_get_field_from_name"),
    API(p_field_get_offset, "il2cpp_field_get_offset"),
    API(p_field_get_type, "il2cpp_field_get_type"),
    API(p_field_static_set_value, "il2cpp_field_static_set_value"),
    API(p_field_static_get_value, "il2cpp_field_static_get_value"),
    API(p_class_from_type, "il2cpp_class_from_type"),
    API(p_class_get_name, "il2cpp_class_get_name"),
    API(p_object_new, "il2cpp_object_new"),
    API(p_string_new, "il2cpp_string_new"),
    API(p_array_new, "il2cpp_array_new"),
    API(p_runtime_invoke, "il2cpp_runtime_invoke"),
    API(p_class_get_type, "il2cpp_class_get_type"),
    API(p_type_get_object, "il2cpp_type_get_object"),
    API(p_thread_attach, "il2cpp_thread_attach"),
    API(p_thread_detach, "il2cpp_thread_detach"),
    API(p_object_get_class, "il2cpp_object_get_class"),
    API(p_gchandle_new, "il2cpp_gchandle_new"),
    API(p_gchandle_free, "il2cpp_gchandle_free"),
    API(p_get_corlib, "il2cpp_get_corlib"),
    API(p_class_get_methods, "il2cpp_class_get_methods"),
    API(p_method_get_name, "il2cpp_method_get_name"),
    API(p_method_get_param_count, "il2cpp_method_get_param_count"),
    API(p_method_get_flags, "il2cpp_method_get_flags"),
    API(p_class_get_nested_types, "il2cpp_class_get_nested_types"),
    API(p_method_get_object, "il2cpp_method_get_object"),
};
#define N_API (sizeof(g_api) / sizeof(g_api[0]))

#include "customdata_targets.h"
#include <math.h>
// Wall performance: measurement for the log, and switches for experiments (bits of g_perf; all off).
static unsigned g_perf;
static uint64_t g_pf_upd_tsc, g_pf_init_tsc, g_pf_init_worst, g_pf_win_tsc;
static unsigned g_pf_upd_n, g_pf_init_n, g_pf_early;
static unsigned g_an_hidden;  // walls skipped this window because they are fully dissolved (customdata.c)
static uint64_t g_pf_mgr[3];  // sparkle manager, head interaction, haptic manager
static inline uint64_t pf_tsc(void) { unsigned lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }
static void tk_frame(void);
static float g_song_time;
int sceKernelRemoveExceptionHandler(int signal);
static void nx_note_spawn(float *ret, void *md, void *note);
static void nx_obst_spawn(float *ret, void *md, void *obst);
static uint64_t g_base; // text segment of Il2CppUserAssemblies.prx (RVA 0)
#define AT(rva) ((void *)(g_base + (rva)))

// ---------------------------------------------------------------- game code (v02.04 RVAs)

// name: label for the log. rva: address in the US game 2.04, used only when the name lookup fails.
// exp, explen: first code bytes the plugin relies on (checked at the address in use).
// sym: "Namespace.Class.Nested$$Method" as the game's metadata names it; ord: which of the methods with
// that name in the class (0 = first). The address comes from the metadata at start, so a build of the
// game with the same code at other addresses (another region) works too.
// sig: 0 = not known, else SIG(parameter count, static) of the method in Beat Saber 2.04.
struct target { const char *name; uint32_t rva; const char *exp; int explen; const char *sym; int ord; int sig; };
#define SIG(argc, is_static) (1 + (argc) + ((is_static) ? 0x100 : 0))
enum {
    T_GET_ENABLE_CUSTOM, T_FROMRESULT_OBJ, T_FROMRESULT_BOOL, T_LOAD_FROM_AB, T_CHECK_FROM_AB, T_ENTITLEMENT,
    T_FUNC_CTOR, T_ACTION_CTOR, T_SPRITE_LOADER_CTOR, T_AUDIO_LOADER_CREATE, T_FS_PREVIEW_CTOR,
    T_BASIC_DATA_CTOR, T_LEVEL_CTOR, T_PACK_CTOR, T_REPO_CTOR, T_FS_LEVEL_DATA_CTOR, T_FILE_DIFF_CTOR,
    T_MODEL_LOAD, T_MODEL_CHECK, T_REPO_ADD, T_REPO_GET, T_EVENTSYSTEM_UPDATE, T_ATSC_UPDATE,
    T_ME_NOTE_SPAWN, T_ME_OBST_SPAWN, T_ME_ROW_FINISH, T_ME_V2_NOTE, T_ME_V2_OBST, T_ME_V3_NOTE, T_ME_V3_BOMB, T_ME_V3_OBST, T_ME_OBST_MERGE, T_LIVENESS, T_ME_NOTE_COPY, T_ME_NOTE_COPYWITH, T_ME_OBST_COPY, NX_TARGET_IDS,
    T_X_RING_FIRST, T_X_RING_ADD, T_X_CUTOUT, T_X_STRETCH_SETALL, T_X_CUTOUT_ANIM, T_COUNT
};
static struct target T[T_COUNT] = {
    [T_GET_ENABLE_CUSTOM] = { "SinglePlayerLevelSelectionFlowCoordinator.get_enableCustomLevels", 0x1C1A250,
                              "\x48\x8b\x87\x08\x01\x00\x00\x0f\xb6\x40\x10\xc3", 12, "SinglePlayerLevelSelectionFlowCoordinator$$get_enableCustomLevels", 0, SIG(0, 0) },
    [T_FROMRESULT_OBJ] = { "Task.FromResult<object>", 0xC3A990, "\x55\x48\x89\xe5\x41\x56\x53\x48\x8b\x46\x38\x48\x89\xfb", 14 },
    [T_FROMRESULT_BOOL] = { "Task.FromResult<bool>", 0xC3A420, "\x55\x48\x89\xe5\x41\x56\x53\x48\x8b\x46\x38\x89\xfb\x48\x85\xc0", 16 },
    [T_LOAD_FROM_AB] = { "BeatmapLevelLoader.LoadBeatmapLevelDataFromAssetBundle", 0x97A790,
                         "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x78", 17, "BeatmapLevelLoader$$LoadBeatmapLevelDataFromAssetBundle", 0, SIG(3, 0) },
    [T_CHECK_FROM_AB] = { "BeatmapLevelLoader.CheckBeatmapLevelDataFromAssetBundleExistsAsync", 0x97A650,
                          "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x58", 17, "BeatmapLevelLoader$$CheckBeatmapLevelDataFromAssetBundleExistsAsync", 0, SIG(3, 0) },
    [T_ENTITLEMENT] = { "BeatmapLevelsEntitlementModel.GetLevelEntitlementStatusAsync", 0x986520,
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x50\x80\x3d", 12, "BeatmapLevelsEntitlementModel$$GetLevelEntitlementStatusAsync", 0, SIG(2, 0) },
    [T_FUNC_CTOR] = { "Func<object,ulong,ulong>.ctor", 0x1241D40, "\x48\x8b\x42\x08\x48\x89\x47\x10\x48\x89\x57\x28\x48\x89\x77\x20", 16 },
    [T_ACTION_CTOR] = { "UnityAction<object>.ctor", 0xF7DC80, "\x48\x8b\x42\x08\x48\x89\x47\x10\x48\x89\x57\x28\x48\x89\x77\x20", 16 },
    [T_SPRITE_LOADER_CTOR] = { "SpriteAsyncLoader.ctor", 0x1D727C0, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16, "SpriteAsyncLoader$$.ctor", 0, SIG(3, 0) },
    [T_AUDIO_LOADER_CREATE] = { "AudioClipAsyncLoader.CreateDefault", 0x1D6E610, "\x55\x48\x89\xe5\x41\x56\x53", 7, "AudioClipAsyncLoader$$CreateDefault", 0, SIG(0, 1) },
    [T_FS_PREVIEW_CTOR] = { "FileSystemPreviewMediaData.ctor", 0x98A3B0, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x18", 17, "FileSystemPreviewMediaData$$.ctor", 0, SIG(5, 0) },
    [T_BASIC_DATA_CTOR] = { "BeatmapBasicData.ctor", 0x97CD90, "\xc5\xf8\x10\x54\x24\x10\x8b\x44\x24\x08\xc5\xfa\x11\x47\x10", 15, "BeatmapBasicData$$.ctor", 0, SIG(10, 0) },
    [T_LEVEL_CTOR] = { "BeatmapLevel.ctor", 0x97DA20, "\xc5\xf8\x10\x74\x24\x28\xc5\xf8\x10\x7c\x24\x08\x8b\x44\x24\x20", 16, "BeatmapLevel$$.ctor", 0, SIG(17, 0) },
    [T_PACK_CTOR] = { "BeatmapLevelPack.ctor", 0x985280, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54", 12, "BeatmapLevelPack$$.ctor", 0, SIG(8, 0) },
    [T_REPO_CTOR] = { "BeatmapLevelsRepository.ctor", 0x985770, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54", 12, "BeatmapLevelsRepository$$.ctor", 0, SIG(1, 0) },
    [T_FS_LEVEL_DATA_CTOR] = { "FileSystemBeatmapLevelData.ctor", 0x989B70, "\x48\x89\x77\x20\x48\x89\x57\x10\x48\x89\x4f\x18\x4c\x89\x47\x28\xc3", 17, "FileSystemBeatmapLevelData$$.ctor", 0, SIG(4, 0) },
    [T_FILE_DIFF_CTOR] = { "FileDifficultyBeatmap.ctor", 0x9898D0, "\x48\x89\x77\x10\x48\x89\x57\x18\xc3", 9, "FileDifficultyBeatmap$$.ctor", 0, SIG(2, 0) },
    [T_MODEL_LOAD] = { "BeatmapLevelsModel.LoadBeatmapLevelDataAsync", 0x9877F0,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x68", 17, "BeatmapLevelsModel$$LoadBeatmapLevelDataAsync", 0, SIG(3, 0) },
    [T_MODEL_CHECK] = { "BeatmapLevelsModel.CheckBeatmapLevelDataExistsAsync", 0x987930,
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x68", 17, "BeatmapLevelsModel$$CheckBeatmapLevelDataExistsAsync", 0, SIG(3, 0) },
    [T_REPO_ADD] = { "BeatmapLevelsRepository.AddBeatmapLevel", 0x985D00, "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x50\x80\x3d", 12, "BeatmapLevelsRepository$$AddBeatmapLevel", 0, SIG(2, 0) },
    [T_EVENTSYSTEM_UPDATE] = { "UnityEngine.EventSystems.EventSystem.Update", 0x31D15B0,
                               "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16, "UnityEngine.EventSystems.EventSystem$$Update", 0, SIG(0, 0) },
    [T_ATSC_UPDATE] = { "AudioTimeSyncController.Update", 0x1B3E500,
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x78", 17, "AudioTimeSyncController$$Update", 0, SIG(0, 0) },
    [T_ME_NOTE_SPAWN] = { "BeatmapObjectSpawnMovementData.GetJumpingNoteSpawnData", 0x1B5C590,
                          "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x48\x83\xec\x48\x44\x8b\x4a\x48", 17, "BeatmapObjectSpawnMovementData$$GetJumpingNoteSpawnData", 0, SIG(1, 0) },
    [T_ME_OBST_SPAWN] = { "BeatmapObjectSpawnMovementData.GetObstacleSpawnData", 0x1B5C890,
                          "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x28\x80\x3d", 19, "BeatmapObjectSpawnMovementData$$GetObstacleSpawnData", 0, SIG(1, 0) },
    [T_ME_ROW_FINISH] = { "BeatmapObjectsInTimeRowProcessor.HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice", 0x3574C0,
                          "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x68", 17, "BeatmapObjectsInTimeRowProcessor$$HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice", 0, SIG(2, 0) },
    [T_ME_V2_NOTE] = { "BeatmapDataLoaderVersion2_6_0AndEarlier.ColorNoteConverter.Convert", 0x9EF220,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x18\x8b\x46\x1c", 20, "BeatmapDataLoaderVersion2_6_0AndEarlier.BeatmapDataLoader.ColorNoteConverter$$Convert", 0, SIG(1, 0) },
    [T_ME_V2_OBST] = { "BeatmapDataLoaderVersion2_6_0AndEarlier.ObstacleConverter.Convert", 0x9EF590,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x18\x80\x3d", 19, "BeatmapDataLoaderVersion2_6_0AndEarlier.BeatmapDataLoader.ObstacleConverter$$Convert", 0, SIG(1, 0) },
    [T_ME_V3_NOTE] = { "BeatmapDataLoaderVersion3.ColorNoteConverter.Convert", 0x9E9090,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x18\xc5\xfa\x10\x46\x10", 22, "BeatmapDataLoaderVersion3.BeatmapDataLoader.ColorNoteConverter$$Convert", 0, SIG(1, 0) },
    [T_ME_V3_BOMB] = { "BeatmapDataLoaderVersion3.BombNoteConverter.Convert", 0x9E91D0,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x10\xc5\xfa\x10\x46\x10", 20, "BeatmapDataLoaderVersion3.BeatmapDataLoader.BombNoteConverter$$Convert", 0, SIG(1, 0) },
    [T_ME_V3_OBST] = { "BeatmapDataLoaderVersion3.ObstacleConverter.Convert", 0x9E92D0,
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x10\x80\x3d", 17, "BeatmapDataLoaderVersion3.BeatmapDataLoader.ObstacleConverter$$Convert", 0, SIG(1, 0) },
    [T_ME_OBST_MERGE] = { "BeatmapDataObstaclesMergingTransform.ProcessData", 0x95F8A0,
                          "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x80\x3d", 13, "BeatmapDataObstaclesMergingTransform.<>c__DisplayClass0_0$$<CreateTransformedData>g__ProcessData|0", 0 },
    [T_LIVENESS] = { "liveness: process object", 0x341230, "\x48\x85\xff\x0f\x84\xca\x00\x00\x00\x55\x48\x89\xe5\x41\x57", 15 },
    [T_ME_NOTE_COPY] = { "NoteData.GetCopy", 0x354C90, "\x55\x48\x89\xe5\x41\x56\x53\x48\x83\xec\x40\x80\x3d", 13, "NoteData$$GetCopy", 0, SIG(0, 0) },
    [T_ME_NOTE_COPYWITH] = { "NoteData.CopyWith", 0x355070, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x58", 17, "NoteData$$CopyWith", 0, SIG(16, 0) },
    [T_ME_OBST_COPY] = { "ObstacleData.GetCopy", 0x3557B0, "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x48\x83\xec\x18\x80\x3d", 15, "ObstacleData$$GetCopy", 0, SIG(0, 0) },
    NX_TARGET_ROWS
    [T_REPO_GET] = { "BeatmapLevelsRepository.GetBeatmapLevelById", 0x985C90, "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x50\x80\x3d", 12, "BeatmapLevelsRepository$$GetBeatmapLevelById", 0, SIG(1, 0) },    [T_X_RING_FIRST] = { "TrackLaneRingsRotationEffect.GetFirstRingDestinationRotationAngle", 0x1CA0100, "", 0,
                         "TrackLaneRingsRotationEffect$$GetFirstRingDestinationRotationAngle", 0, SIG(0, 0) },
    [T_X_RING_ADD] = { "TrackLaneRingsRotationEffect.AddRingRotationEffect", 0x1C9FCC0, "", 0,
                       "TrackLaneRingsRotationEffect$$AddRingRotationEffect", 0, SIG(4, 0) },
    [T_X_CUTOUT] = { "CutoutEffect.SetCutout(float)", 0x1C635D0, "", 0, "CutoutEffect$$SetCutout", 0, SIG(1, 0) },
    [T_X_STRETCH_SETALL] = { "StretchableObstacle.SetAllProperties", 0x1C51C70, "", 0, "StretchableObstacle$$SetAllProperties", 0, SIG(5, 0) },
    [T_X_CUTOUT_ANIM] = { "CutoutAnimateEffect.SetCutout", 0x1C63370, "", 0, "CutoutAnimateEffect$$SetCutout", 0, SIG(1, 0) },

};


// Field offsets of game classes: one variable per field, see fields.h. resolve_fields() sets them at start.
enum { FLD_INSIDE = 1 };
#define FIELD(var, cls, name, off, flag) static int32_t var = off;
#include "fields.h"
#undef FIELD
static const struct field { int32_t *var; const char *id, *cls, *name; int32_t flag; } g_fields[] = {
#define FIELD(var, cls, name, off, flag) { &var, #var, cls, name, flag },
#include "fields.h"
#undef FIELD
};

typedef void *(*FromResultObj_t)(void *result, const MethodInfo *mi);
typedef void *(*FromResultBool_t)(bool result, const MethodInfo *mi);
typedef void (*DelegateCtor_t)(void *self, void *target, const MethodInfo *method, const MethodInfo *mi);
typedef void (*SpriteLoaderCtor_t)(void *self, void *loadFunc, void *destroyFunc, int cacheSize, const MethodInfo *mi);
typedef void *(*AudioLoaderCreate_t)(const MethodInfo *mi);
typedef void (*FsPreviewCtor_t)(void *self, void *spriteLoader, void *audioLoader, void *rootPath, void *coverPath,
                                void *previewAudioPath, const MethodInfo *mi);
typedef void (*BasicDataCtor_t)(void *self, float njs, float njo, void *envName, void *colorScheme, int notes,
                                int cuttable, int obstacles, int bombs, void *mappers, void *lighters, const MethodInfo *mi);
typedef void (*LevelCtor_t)(void *self, int version, bool hasPrecalculatedData, void *levelID, void *songName,
                            void *songSubName, void *songAuthorName, void *allMappers, void *allLighters, float bpm,
                            float integratedLufs, float songTimeOffset, float previewStartTime, float previewDuration,
                            float songDuration, int contentRating, void *previewMediaData, void *basicDatas,
                            const MethodInfo *mi);
typedef void (*PackCtor_t)(void *self, void *packID, void *packName, void *shortPackName, void *cover, void *smallCover,
                           int buyOption, void *levels, int contentRating, const MethodInfo *mi);
typedef void (*RepoCtor_t)(void *self, void *packs, const MethodInfo *mi);
typedef void (*FsLevelDataCtor_t)(void *self, void *name, void *audioClipPath, void *audioDataPath, void *difficultyBeatmaps,
                                  const MethodInfo *mi);
typedef void (*FileDiffCtor_t)(void *self, void *beatmapPath, void *lightshowPath, const MethodInfo *mi);

typedef void *(*LoadFromAB_t)(void *self, void *level, int version, void *ct, const MethodInfo *mi);
typedef void *(*CheckFromAB_t)(void *self, void *level, int version, void *ct, const MethodInfo *mi);
typedef void *(*Entitlement_t)(void *self, void *levelId, void *ct, const MethodInfo *mi);

static FromResultObj_t o_FromResultObj;
static LoadFromAB_t o_LoadFromAB;
typedef void *(*ModelLoad_t)(void *self, void *levelId, int version, void *ct, const MethodInfo *mi);
static ModelLoad_t o_ModelLoad, o_ModelCheck;
typedef void (*RepoAdd_t)(void *self, void *level, void *packId, const MethodInfo *mi);
typedef void *(*RepoGet_t)(void *self, void *levelId, const MethodInfo *mi);
static CheckFromAB_t o_CheckFromAB;
static Entitlement_t o_Entitlement;

// classes
static const Il2CppImage *g_img_game, *g_img_media, *g_img_core, *g_corlib;
static Il2CppClass *c_String, *c_BeatmapLevel, *c_BeatmapBasicData, *c_BeatmapLevelPack, *c_Repo, *c_FsLevelData,
    *c_FileDiff, *c_FsPreview, *c_SpriteLoader, *c_MediaLoader, *c_CharacteristicSO, *c_Resources;
static Il2CppClass *c_BasicDict, *c_FileDiffDict, *c_LoadFunc, *c_DestroyFunc;
static const MethodInfo *m_BasicDict_ctor, *m_BasicDict_Add, *m_FileDiffDict_ctor, *m_FileDiffDict_Add,
    *m_FindObjectsOfTypeAll, *m_LoadSpriteAsync, *m_DestroySprite;

// ---------------------------------------------------------------- strings

static void str_to_utf8(void *s, char *out, int cap) {
    out[0] = 0;
    if (!s) return;
    int len = *(int32_t *)((char *)s + 0x10);
    const uint16_t *ch = (const uint16_t *)((char *)s + 0x14);
    int o = 0;
    for (int i = 0; i < len && o < cap - 4; i++) {
        uint32_t c = ch[i];
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = 0xC0 | (c >> 6); out[o++] = 0x80 | (c & 0x3F); }
        else { out[o++] = 0xE0 | (c >> 12); out[o++] = 0x80 | ((c >> 6) & 0x3F); out[o++] = 0x80 | (c & 0x3F); }
    }
    out[o] = 0;
}

static void *S(const char *s) { return s ? p_string_new(s) : NULL; }

static void **arr_data(void *arr) { return (void **)((char *)arr + 0x20); }
static uintptr_t arr_len(void *arr) { return *(uintptr_t *)((char *)arr + 0x18); }

static void *str_array(const char **items, int n) {
    void *a = p_array_new(c_String, n);
    for (int i = 0; i < n; i++) arr_data(a)[i] = S(items[i]);
    return a;
}

static const char *cls_name(void *obj) { return obj ? p_class_get_name(p_object_get_class(obj)) : "null"; }

static Il2CppObject *invoke(const char *what, const MethodInfo *m, void *obj, void **args) {
    Il2CppObject *exc = NULL;
    Il2CppObject *r = p_runtime_invoke(m, obj, args, &exc);
    if (exc) slog("ERROR %s threw %s", what, cls_name(exc));
    return exc ? NULL : r;
}

// ---------------------------------------------------------------- tiny JSON

typedef struct jv {
    char t; // o a s n b z
    const char *key; int keylen;
    char *s; double num;
    struct jv *child, *next;
} jv;

static const char *jskip(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }

static const char *jparse(const char *p, jv **out);

static const char *g_jerr; // where the last parse gave up

// Own number parser: libc strtod is not trusted inside the game process.
static const char *jnumber(const char *p, double *out) {
    const char *s = p;
    double sign = 1, v = 0;
    if (*p == '-') { sign = -1; p++; } else if (*p == '+') p++;
    const char *d = p;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    if (*p == '.') {
        p++;
        double f = 0.1;
        while (*p >= '0' && *p <= '9') { v += (*p++ - '0') * f; f *= 0.1; }
    }
    if (p == d || (p == d + 1 && *d == '.')) return NULL;
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        int es = 1, ex = 0;
        if (*q == '-') { es = -1; q++; } else if (*q == '+') q++;
        if (*q >= '0' && *q <= '9') {
            while (*q >= '0' && *q <= '9' && ex < 400) ex = ex * 10 + (*q++ - '0');
            while (ex-- > 0) v = es > 0 ? v * 10 : v / 10;
            p = q;
        }
    }
    (void)s;
    *out = sign * v;
    return p;
}

static const char *jstring(const char *p, char **out) {
    // p at opening quote
    p++;
    size_t cap = 64, n = 0;
    char *b = malloc(cap);
    while (*p && *p != '"') {
        uint32_t c = (unsigned char)*p++;
        if (c == '\\') {
            char e = *p++;
            if (e == 'n') c = '\n'; else if (e == 't') c = '\t'; else if (e == 'r') c = '\r';
            else if (e == 'b') c = '\b'; else if (e == 'f') c = '\f';
            else if (e == 'u') {
                c = 0;
                for (int i = 0; i < 4 && *p; i++, p++) {
                    char h = *p; c <<= 4;
                    c |= (h >= '0' && h <= '9') ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 : (h >= 'A' && h <= 'F') ? h - 'A' + 10 : 0;
                }
            } else c = (unsigned char)e;
            if (n + 4 >= cap) { cap *= 2; b = realloc(b, cap); }
            if (c < 0x80) b[n++] = (char)c;
            else if (c < 0x800) { b[n++] = 0xC0 | (c >> 6); b[n++] = 0x80 | (c & 0x3F); }
            else { b[n++] = 0xE0 | (c >> 12); b[n++] = 0x80 | ((c >> 6) & 0x3F); b[n++] = 0x80 | (c & 0x3F); }
            continue;
        }
        if (n + 2 >= cap) { cap *= 2; b = realloc(b, cap); }
        b[n++] = (char)c;
    }
    b[n] = 0;
    *out = b;
    return *p == '"' ? p + 1 : p;
}

static const char *jparse(const char *p, jv **out) {
    p = jskip(p);
    jv *v = calloc(1, sizeof(jv));
    *out = v;
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        v->t = *p == '{' ? 'o' : 'a';
        p = jskip(p + 1);
        jv **tail = &v->child;
        while (*p && *p != close) {
            const char *key = NULL; int keylen = 0;
            if (v->t == 'o') {
                if (*p != '"') { g_jerr = p; return NULL; }
                key = p + 1;
                const char *q = key;
                while (*q && *q != '"') { if (*q == '\\' && q[1]) q++; q++; }
                keylen = (int)(q - key);
                p = jskip(q + 1);
                if (*p != ':') { g_jerr = p; return NULL; }
                p++;
            }
            jv *c;
            p = jparse(p, &c);
            if (!p) return NULL;
            c->key = key; c->keylen = keylen;
            *tail = c; tail = &c->next;
            p = jskip(p);
            if (*p == ',') p = jskip(p + 1);
        }
        if (!*p) { g_jerr = p; return NULL; }
        return p + 1;
    }
    if (*p == '"') { v->t = 's'; return jstring(p, &v->s); }
    if (!strncmp(p, "true", 4)) { v->t = 'b'; v->num = 1; return p + 4; }
    if (!strncmp(p, "false", 5)) { v->t = 'b'; v->num = 0; return p + 5; }
    if (!strncmp(p, "null", 4)) { v->t = 'z'; return p + 4; }
    v->t = 'n';
    const char *e = jnumber(p, &v->num);
    if (!e) g_jerr = p;
    return e;
}

static jv *jget(jv *o, const char *key) {
    if (!o || o->t != 'o') return NULL;
    int kl = (int)strlen(key);
    for (jv *c = o->child; c; c = c->next)
        if (c->keylen == kl && !memcmp(c->key, key, kl)) return c;
    return NULL;
}
static const char *jstr(jv *o, const char *key, const char *def) { jv *v = jget(o, key); return v && v->t == 's' ? v->s : def; }
static double jnum(jv *o, const char *key, double def) { jv *v = jget(o, key); return v && v->t == 'n' ? v->num : def; }

// ---------------------------------------------------------------- files

static char *read_file(const char *path, size_t *size_out) {
    // Reads to EOF; does not rely on the stat size.
    int fd = sceKernelOpen(path, K_O_RDONLY, 0);
    if (fd < 0) return NULL;
    size_t cap = 64 * 1024, got = 0;
    char *b = malloc(cap + 1);
    for (;;) {
        if (got == cap) {
            if (cap >= 64u * 1024 * 1024) break;
            cap *= 2;
            b = realloc(b, cap + 1);
        }
        int r = sceKernelRead(fd, b + got, cap - got);
        if (r <= 0) break;
        got += r;
    }
    sceKernelClose(fd);
    b[got] = 0;
    if (size_out) *size_out = got;
    return b;
}

static bool file_exists(const char *path) { OrbisKernelStat st; return sceKernelStat(path, &st) == 0; }

// Song length from the last Ogg page granule position and the Vorbis identification header sample rate.
static float ogg_duration(const char *path) {
    int fd = sceKernelOpen(path, K_O_RDONLY, 0);
    if (fd < 0) return 0;
    uint8_t head[512];
    int hn = sceKernelRead(fd, head, sizeof(head));
    uint32_t rate = 0;
    for (int i = 0; i + 16 < hn; i++)
        if (head[i] == 1 && !memcmp(head + i + 1, "vorbis", 6)) { memcpy(&rate, head + i + 12, 4); break; }
    off_t size = sceKernelLseek(fd, 0, 2);
    off_t from = size > 65536 ? size - 65536 : 0;
    sceKernelLseek(fd, from, 0);
    uint8_t *tail = malloc(65536);
    int tn = sceKernelRead(fd, tail, 65536);
    sceKernelClose(fd);
    int64_t granule = -1;
    for (int i = tn - 27; i >= 0; i--)
        if (!memcmp(tail + i, "OggS", 4)) { memcpy(&granule, tail + i + 6, 8); break; }
    free(tail);
    if (!rate || granule <= 0) return 0;
    return (float)((double)granule / rate);
}

// ---------------------------------------------------------------- songs

#define MAX_DIFFS 16
// What Info.dat says about one difficulty in its `_customData`. `_requirements` and `_suggestions` decide which mod
// data applies, as on PC: Chroma data only when "Chroma" is in either list, Noodle Extensions data only when "Noodle
// Extensions" is in the requirements. The colours are the map's own (SongCore): they replace the colours of the
// scheme the level starts with.
enum { DC_LEFT, DC_RIGHT, DC_ENV0, DC_ENV1, DC_ENV0B, DC_ENV1B, DC_WALL, DC_ENVW, DC_ENVWB, DC_N };
struct diff { void *characteristic; int difficulty; char file[128]; float njs, njo;
              bool req_noodle, req_chroma; uint16_t cols; float col[DC_N][4]; };
struct song {
    char levelId[192];
    char dir[256];
    char songFile[128];
    int ndiffs;
    struct diff diffs[MAX_DIFFS];
    void *level; // BeatmapLevel, kept alive by the custom repository
};
struct songlist { int n; struct song *songs; };
static struct songlist *volatile g_songs; // replaced on every scan, never freed

static struct song *find_song(void *levelIdStr) {
    struct songlist *sl = g_songs;
    if (!sl || !levelIdStr) return NULL;
    char id[192];
    str_to_utf8(levelIdStr, id, sizeof(id));
    if (strncmp(id, LEVEL_PREFIX, sizeof(LEVEL_PREFIX) - 1) != 0) return NULL;
    for (int i = 0; i < sl->n; i++)
        if (!strcmp(sl->songs[i].levelId, id)) return &sl->songs[i];
    return NULL;
}

static int difficulty_from_name(const char *s) {
    if (!strcmp(s, "Easy")) return 0;
    if (!strcmp(s, "Normal")) return 1;
    if (!strcmp(s, "Hard")) return 2;
    if (!strcmp(s, "Expert")) return 3;
    if (!strcmp(s, "ExpertPlus")) return 4;
    return -1;
}

#define MAX_CHARS 16
static void *g_char_so[MAX_CHARS];
static char g_char_name[MAX_CHARS][32];
static int g_nchars;

static void load_characteristics(void) {
    if (g_nchars) return;
    void *type = p_type_get_object(p_class_get_type(c_CharacteristicSO));
    void *args[1] = { type };
    void *arr = invoke("Resources.FindObjectsOfTypeAll(BeatmapCharacteristicSO)", m_FindObjectsOfTypeAll, NULL, args);
    if (!arr) return;
    uintptr_t n = arr_len(arr);
    for (uintptr_t i = 0; i < n && g_nchars < MAX_CHARS; i++) {
        void *so = arr_data(arr)[i];
        if (!so) continue;
        str_to_utf8(*(void **)((char *)so + OFF_CHAR_SERNAME), g_char_name[g_nchars], 32);
        g_char_so[g_nchars++] = so;
        slog("characteristic %p '%s'", so, g_char_name[g_nchars - 1]);
    }
}

static void *characteristic(const char *name) {
    for (int i = 0; i < g_nchars; i++)
        if (!strcmp(g_char_name[i], name)) return g_char_so[i];
    return NULL;
}

static void *g_sprite_loader, *g_audio_loader;

static bool make_loaders(void) {
    if (g_sprite_loader) return true;
    void *f = p_object_new(c_LoadFunc);
    ((DelegateCtor_t)AT(T[T_FUNC_CTOR].rva))(f, NULL, m_LoadSpriteAsync, NULL);
    void *a = p_object_new(c_DestroyFunc);
    ((DelegateCtor_t)AT(T[T_ACTION_CTOR].rva))(a, NULL, m_DestroySprite, NULL);
    void *sl = p_object_new(c_SpriteLoader);
    ((SpriteLoaderCtor_t)AT(T[T_SPRITE_LOADER_CTOR].rva))(sl, f, a, 20, NULL);
    void *al = ((AudioLoaderCreate_t)AT(T[T_AUDIO_LOADER_CREATE].rva))(NULL);
    p_gchandle_new(sl, false);
    p_gchandle_new(al, false);
    g_sprite_loader = sl;
    g_audio_loader = al;
    slog("loaders: sprite %p (%s), audio %p (%s)", sl, cls_name(sl), al, cls_name(al));
    return sl && al;
}

// Builds the BeatmapLevel for one song folder; fills *out for later level data requests.
static void *build_level(const char *folder, struct song *out) {
    char path[512];
    snprintf(out->dir, sizeof(out->dir), "%s/%s", LEVELS_DIR, folder);
    snprintf(path, sizeof(path), "%s/Info.dat", out->dir);
    if (!file_exists(path)) snprintf(path, sizeof(path), "%s/info.dat", out->dir);
    size_t tlen = 0;
    char *txt = read_file(path, &tlen);
    if (!txt) { slog("song %s: no Info.dat", folder); return NULL; }
    const char *body = txt;
    if (tlen >= 3 && !memcmp(txt, "\xEF\xBB\xBF", 3)) body += 3; // UTF-8 BOM
    jv *info = NULL;
    g_jerr = NULL;
    if (!jparse(body, &info) || !info || info->t != 'o') {
        slog("song %s: Info.dat parse failed: %zu bytes read, stopped at offset %ld near '%.24s'", folder, tlen,
             g_jerr ? (long)(g_jerr - txt) : -1L, g_jerr ? g_jerr : "?");
        return NULL;
    }
    const char *ver = jstr(info, "_version", jstr(info, "version", "?"));
    if (ver[0] != '2') { slog("song %s: Info.dat version %s not supported", folder, ver); return NULL; }

    snprintf(out->levelId, sizeof(out->levelId), LEVEL_PREFIX "%s", folder);
    snprintf(out->songFile, sizeof(out->songFile), "%s", jstr(info, "_songFilename", "song.egg"));
    const char *env = jstr(info, "_environmentName", "DefaultEnvironment");
    const char *levelAuthor = jstr(info, "_levelAuthorName", "");

    void *basic = p_object_new(c_BasicDict);
    invoke("BasicDict.ctor", m_BasicDict_ctor, basic, NULL);
    const char *mappers[1] = { levelAuthor };
    void *mapperArr = str_array(mappers, 1), *lighterArr = str_array(NULL, 0);
    out->ndiffs = 0;
    jv *sets = jget(info, "_difficultyBeatmapSets");
    for (jv *set = sets ? sets->child : NULL; set; set = set->next) {
        const char *cname = jstr(set, "_beatmapCharacteristicName", "");
        void *ch = characteristic(cname);
        if (!ch) { slog("song %s: characteristic '%s' unknown, skipped", folder, cname); continue; }
        jv *diffs = jget(set, "_difficultyBeatmaps");
        for (jv *d = diffs ? diffs->child : NULL; d && out->ndiffs < MAX_DIFFS; d = d->next) {
            int dif = difficulty_from_name(jstr(d, "_difficulty", ""));
            if (dif < 0) continue;
            struct diff *df = &out->diffs[out->ndiffs++];
            df->characteristic = ch;
            df->difficulty = dif;
            snprintf(df->file, sizeof(df->file), "%s", jstr(d, "_beatmapFilename", ""));
            df->njs = (float)jnum(d, "_noteJumpMovementSpeed", 0);
            df->njo = (float)jnum(d, "_noteJumpStartBeatOffset", 0);
            df->req_noodle = df->req_chroma = false; df->cols = 0;
            jv *dcd = jget(d, "_customData");
            if (dcd && dcd->t == 'o') {
                static const char *const lists[2] = { "_requirements", "_suggestions" };
                static const char *const cols[DC_N] = { "_colorLeft", "_colorRight", "_envColorLeft", "_envColorRight",
                                                        "_envColorLeftBoost", "_envColorRightBoost", "_obstacleColor", "_envColorWhite",
                                                        "_envColorWhiteBoost" };
                for (int l = 0; l < 2; l++) {
                    jv *a = jget(dcd, lists[l]);
                    for (jv *x = a && a->t == 'a' ? a->child : NULL; x; x = x->next) {
                        if (x->t != 's' || !x->s) continue;
                        if (!strcmp(x->s, "Chroma")) df->req_chroma = true;
                        if (l == 0 && !strcmp(x->s, "Noodle Extensions")) df->req_noodle = true;
                    }
                }
                for (int i = 0; i < DC_N; i++) {
                    jv *cv = jget(dcd, cols[i]);
                    if (!cv || cv->t != 'o') continue;
                    df->col[i][0] = (float)jnum(cv, "r", 0); df->col[i][1] = (float)jnum(cv, "g", 0);
                    df->col[i][2] = (float)jnum(cv, "b", 0); df->col[i][3] = (float)jnum(cv, "a", 1);
                    df->cols |= (uint16_t)(1 << i);
                }
            }
            void *bd = p_object_new(c_BeatmapBasicData);
            ((BasicDataCtor_t)AT(T[T_BASIC_DATA_CTOR].rva))(bd, df->njs, df->njo, S(env), NULL, 0, 0, 0, 0, mapperArr,
                                                           lighterArr, NULL);
            struct { void *ch; int32_t dif; int32_t pad; } key = { ch, dif, 0 };
            void *args[2] = { &key, bd };
            invoke("BasicDict.Add", m_BasicDict_Add, basic, args);
        }
    }
    if (!out->ndiffs) { slog("song %s: no playable difficulties", folder); return NULL; }

    char audio[512], root[512];
    snprintf(audio, sizeof(audio), "%s/%s", out->dir, out->songFile);
    float duration = ogg_duration(audio);
    snprintf(root, sizeof(root), "file://%s", out->dir);
    void *preview = p_object_new(c_FsPreview);
    ((FsPreviewCtor_t)AT(T[T_FS_PREVIEW_CTOR].rva))(preview, g_sprite_loader, g_audio_loader, S(root),
                                                   S(jstr(info, "_coverImageFilename", "cover.jpg")), S(out->songFile), NULL);
    void *level = p_object_new(c_BeatmapLevel);
    ((LevelCtor_t)AT(T[T_LEVEL_CTOR].rva))(
        level, 0, false, S(out->levelId), S(jstr(info, "_songName", folder)), S(jstr(info, "_songSubName", "")),
        S(jstr(info, "_songAuthorName", "")), mapperArr, lighterArr, (float)jnum(info, "_beatsPerMinute", 120), 0.0f,
        (float)jnum(info, "_songTimeOffset", 0), (float)jnum(info, "_previewStartTime", 0),
        (float)jnum(info, "_previewDuration", 10), duration, 1 /* Safe */, preview, basic, NULL);
    slog("song %s: level %p id=%s diffs=%d duration=%.1f env=%s audio=%s", folder, level, out->levelId, out->ndiffs,
         duration, env, out->songFile);
    return level; // the Info.dat text and JSON tree are kept (never freed)
}

static void *g_repo;
static uint32_t g_repo_handle;

static void *build_repository(void) {
    load_characteristics();
    if (!g_nchars) { slog("ERROR no BeatmapCharacteristicSO found"); return NULL; }
    if (!make_loaders()) return NULL;
    int fd = sceKernelOpen(LEVELS_DIR, K_O_RDONLY | K_O_DIRECTORY, 0);
    if (fd < 0) { slog("ERROR open %s: %#x", LEVELS_DIR, fd); return NULL; }
    struct songlist *sl = calloc(1, sizeof(*sl));
    // Up to MAX_SONGS levels (the first version stopped at 64 and left the rest out without a word). The list is
    // mapped from the system: the C library heap of the game is nearly full.
    enum { MAX_SONGS = 512 };
    void *mapped = NULL;
    if (sceKernelMmap(0, (MAX_SONGS * sizeof(struct song) + 0x3FFF) & ~(size_t)0x3FFF, VM_PROT_ALL, 0x1000 | 0x2, -1, 0, &mapped) < 0) mapped = NULL;
    sl->songs = mapped;
    static void *levels[MAX_SONGS];
    bool full = false;
    int nlev = 0;
    char buf[4096];
    int r;
    while ((r = sceKernelGetdents(fd, buf, sizeof(buf))) > 0) {
        for (int off = 0; off < r;) {
            uint16_t reclen = *(uint16_t *)(buf + off + 4);
            uint8_t type = *(uint8_t *)(buf + off + 6);
            uint8_t namlen = *(uint8_t *)(buf + off + 7);
            char name[256];
            memcpy(name, buf + off + 8, namlen);
            name[namlen] = 0;
            off += reclen ? reclen : r;
            if (type != 4 /* DT_DIR */ || name[0] == '.' || !sl->songs) continue;
            if (nlev >= MAX_SONGS) { if (!full) slog("song list: more than %d levels, the rest is LEFT OUT", MAX_SONGS); full = true; continue; }
            void *lvl = build_level(name, &sl->songs[sl->n]);
            if (lvl) { sl->songs[sl->n].level = lvl; levels[nlev++] = lvl; sl->n++; }
        }
    }
    sceKernelClose(fd);
    g_songs = sl;
    void *arr = p_array_new(c_BeatmapLevel, nlev);
    for (int i = 0; i < nlev; i++) arr_data(arr)[i] = levels[i];
    void *pack = p_object_new(c_BeatmapLevelPack);
    ((PackCtor_t)AT(T[T_PACK_CTOR].rva))(pack, S("custom_levels"), S("Custom Levels"), S("Custom"), NULL, NULL,
                                         1 /* DisableBuyOption */, arr, 1 /* Safe */, NULL);
    void *packs = p_array_new(c_BeatmapLevelPack, 1);
    arr_data(packs)[0] = pack;
    void *repo = p_object_new(c_Repo);
    ((RepoCtor_t)AT(T[T_REPO_CTOR].rva))(repo, packs, NULL);
    uint32_t h = p_gchandle_new(repo, false);
    if (g_repo_handle) p_gchandle_free(g_repo_handle);
    g_repo_handle = h;
    g_repo = repo;
    slog("repository %p (%s): pack %p with %d levels", repo, cls_name(repo), pack, nlev);
    return repo;
}

// ---------------------------------------------------------------- hooks

// MethodInfo of Task.FromResult<T> for three result types (set at start by inflate1).
static void *g_mi_repo, *g_mi_bool, *g_mi_obj;
static void **const g_slot_repo = &g_mi_repo, **const g_slot_bool = &g_mi_bool, **const g_slot_obj = &g_mi_obj;
static int g_repo_calls;

static void *hk_FromResultObj(void *result, const MethodInfo *mi) {
    if (result == NULL && mi && mi == *g_slot_repo) {
        int n = ++g_repo_calls;
        slog("Task.FromResult<BeatmapLevelsRepository>(null) #%d -> building custom repository", n);
        void *repo = build_repository();
        if (repo) result = repo;
    }
    return o_FromResultObj(result, mi);
}

static void *hk_LoadFromAB(void *self, void *level, int version, void *ct, const MethodInfo *mi) {
    struct song *s = level ? find_song(*(void **)((char *)level + OFF_LEVEL_LEVELID)) : NULL;
    if (!s) return o_LoadFromAB(self, level, version, ct, mi);
    void *dict = p_object_new(c_FileDiffDict);
    invoke("FileDiffDict.ctor", m_FileDiffDict_ctor, dict, NULL);
    char path[512];
    for (int i = 0; i < s->ndiffs; i++) {
        snprintf(path, sizeof(path), "%s/%s", s->dir, s->diffs[i].file);
        void *fd = p_object_new(c_FileDiff);
        ((FileDiffCtor_t)AT(T[T_FILE_DIFF_CTOR].rva))(fd, S(path), NULL, NULL);
        struct { void *ch; int32_t dif; int32_t pad; } key = { s->diffs[i].characteristic, s->diffs[i].difficulty, 0 };
        void *args[2] = { &key, fd };
        invoke("FileDiffDict.Add", m_FileDiffDict_Add, dict, args);
    }
    char audio[512];
    snprintf(audio, sizeof(audio), "file://%s/%s", s->dir, s->songFile);
    void *data = p_object_new(c_FsLevelData);
    ((FsLevelDataCtor_t)AT(T[T_FS_LEVEL_DATA_CTOR].rva))(data, S(s->levelId), S(audio), NULL, dict, NULL);
    slog("LoadBeatmapLevelDataFromAssetBundle(%s) -> FileSystemBeatmapLevelData %p, audio %s", s->levelId, data, audio);
    return o_FromResultObj(data, *g_slot_obj);
}

static void *hk_CheckFromAB(void *self, void *level, int version, void *ct, const MethodInfo *mi) {
    struct song *s = level ? find_song(*(void **)((char *)level + OFF_LEVEL_LEVELID)) : NULL;
    if (!s) return o_CheckFromAB(self, level, version, ct, mi);
    slog("CheckBeatmapLevelDataFromAssetBundleExistsAsync(%s) -> true", s->levelId);
    return ((FromResultBool_t)AT(T[T_FROMRESULT_BOOL].rva))(true, *g_slot_bool);
}

// The model looks a level up in its own repositories before it asks the loader, so the custom levels
// have to be registered there. Runs on every load/check call; levels already present are left alone.
static void inject_levels(void *model, const char *why) {
    struct songlist *sl = g_songs;
    if (!model || !sl) return;
    const int offs[2] = { OFF_MODEL_ALL_LOADED, OFF_MODEL_ALL_EXISTING };
    for (int r = 0; r < 2; r++) {
        void *repo = *(void **)((char *)model + offs[r]);
        if (!repo) { slog("%s: model %p repository +%#x is null", why, model, offs[r]); continue; }
        int added = 0;
        for (int i = 0; i < sl->n; i++) {
            void *id = S(sl->songs[i].levelId);
            if (((RepoGet_t)AT(T[T_REPO_GET].rva))(repo, id, NULL)) continue;
            ((RepoAdd_t)AT(T[T_REPO_ADD].rva))(repo, sl->songs[i].level, S("custom_levels"), NULL);
            added++;
        }
        if (added) slog("%s: added %d custom levels to model %p repository +%#x (%p)", why, added, model, offs[r], repo);
    }
}

// The custom level whose data the game asked for last ("" for a level of the game). Effects that change the whole
// scene (environment, player track) are applied only while this is the level whose file was parsed last.
static char g_cur_level[160];
static void *hk_ModelLoad(void *self, void *levelId, int version, void *ct, const MethodInfo *mi) {
    struct song *s = find_song(levelId);
    snprintf(g_cur_level, sizeof(g_cur_level), "%s", s ? s->levelId : "");
    if (s) { slog("BeatmapLevelsModel.LoadBeatmapLevelDataAsync(%s, version %d)", s->levelId, version); inject_levels(self, "load"); }
    return o_ModelLoad(self, levelId, version, ct, mi);
}

// The difficulty of the running custom level. `chars` > 0: the caller knows only the difficulty and the length of the
// file's text; when the song has this difficulty in more than one characteristic, the file of the nearest size wins.
static const struct diff *cur_diff(void *characteristic, int difficulty, long chars) {
    struct songlist *sl = g_songs;
    const struct song *s = NULL;
    for (int i = 0; sl && g_cur_level[0] && i < sl->n; i++) if (!strcmp(sl->songs[i].levelId, g_cur_level)) s = &sl->songs[i];
    if (!s) return NULL;
    const struct diff *best = NULL; long best_d = 0; int same = 0;
    for (int i = 0; i < s->ndiffs; i++) {
        const struct diff *d = &s->diffs[i];
        if (d->difficulty != difficulty) continue;
        if (characteristic) { if (d->characteristic == characteristic) return d; continue; }
        same++;
        char path[512]; OrbisKernelStat st;
        snprintf(path, sizeof(path), "%s/%s", s->dir, d->file);
        long dist = sceKernelStat(path, &st) == 0 ? (long)st.st_size - chars : 1L << 40;
        if (dist < 0) dist = -dist;
        if (!best || dist < best_d) { best = d; best_d = dist; }
    }
    if (same > 1 && best) slog("difficulty %d is in %d characteristics: file %s taken by size", difficulty, same, best->file);
    return best;
}

static void *hk_ModelCheck(void *self, void *levelId, int version, void *ct, const MethodInfo *mi) {
    struct song *s = find_song(levelId);
    if (s) { slog("BeatmapLevelsModel.CheckBeatmapLevelDataExistsAsync(%s, version %d)", s->levelId, version); inject_levels(self, "check"); }
    return o_ModelCheck(self, levelId, version, ct, mi);
}

static const MethodInfo *m_HashSet_Add;

static void *hk_Entitlement(void *self, void *levelId, void *ct, const MethodInfo *mi) {
    struct song *s = find_song(levelId);
    if (s && self) {
        void *set = *(void **)((char *)self + OFF_ENT_ALWAYS_IDS);
        if (set) {
            if (!m_HashSet_Add) m_HashSet_Add = p_class_get_method_from_name(p_object_get_class(set), "Add", 1);
            void *args[1] = { levelId };
            Il2CppObject *r = m_HashSet_Add ? invoke("HashSet<string>.Add", m_HashSet_Add, set, args) : NULL;
            slog("GetLevelEntitlementStatusAsync(%s): added to always-owned set %p (%s) -> %s", s->levelId, set,
                 cls_name(set), r ? (*(uint8_t *)((char *)r + 0x10) ? "added" : "already there") : "no result");
        }
    }
    return o_Entitlement(self, levelId, ct, mi);
}

// ---------------------------------------------------------------- hook install

// Own detour: copies whole instructions until >= 14 bytes. RIP-relative `cmp byte [rip+d32], imm8` (80 3D)
// becomes `push rax; movabs rax, abs; cmp byte [rax], imm8; pop rax`. Anything else relative is refused.
static uint8_t *g_stub_page;
static int g_stub_used;

static void emit_jmp_abs(uint8_t *p, int *n, uint64_t to) {
    p[(*n)++] = 0xFF; p[(*n)++] = 0x25;
    memset(p + *n, 0, 4); *n += 4;
    memcpy(p + *n, &to, 8); *n += 8;
}

static const MethodInfo *g_tmi[T_COUNT];  // the method each target was found as, by name (NULL: not found by name)
// A target is good when the game has it under the same name with the same parameters. Its code may differ from
// Beat Saber 2.04 then (another game version): the detour refuses code it cannot move. A target without a known
// signature, or one not found by name, must start with the bytes of 2.04.
static int check_target(int i) {
    const struct target *t = &T[i];
    uint8_t *fn = AT(t->rva);
    char hb[3 * 20 + 1];
    hexbytes(hb, fn, 20);
    int same_sig = 0;
    if (t->sig && g_tmi[i]) {
        uint32_t iflags = 0;
        int argc = (int)p_method_get_param_count(g_tmi[i]), is_static = (p_method_get_flags(g_tmi[i], &iflags) & 0x10) != 0;
        if (argc != ((t->sig - 1) & 0xFF) || is_static != ((t->sig >> 8) & 1)) {
            slog("SIGNATURE %-69s has %d parameters%s, expected %d%s", t->name, argc, is_static ? ", static" : "", (t->sig - 1) & 0xFF, (t->sig >> 8) & 1 ? ", static" : "");
            return 0;
        }
        same_sig = 1;
    }
    if (t->explen && memcmp(fn, t->exp, t->explen) != 0) {
        if (!same_sig) { slog("MISMATCH %-70s rva %#x: %s", t->name, t->rva, hb); return 0; }
        slog("differs  %-70s rva %#x: %s (same name and parameters: used)", t->name, t->rva, hb);
        return 1;
    }
    slog("ok       %-70s rva %#x: %s", t->name, t->rva, hb);
    return 1;
}

static int detour(int i, void *hook, void **orig) {
    uint8_t *fn = AT(T[i].rva);
    if (!g_stub_page) {
        void *p = NULL;
        int r = sceKernelMmap(0, 0x4000, VM_PROT_ALL, 0x1000 | 0x2, -1, 0, &p);
        if (r < 0 || !p) { slog("ERROR stub mmap %x", r); return 0; }
        g_stub_page = p;
    }
    uint8_t buf[128];
    int n = 0, stolen = 0;
    while (stolen < 14) {
        hde64s hs;
        const uint8_t *ip = fn + stolen;
        if (ip[0] == 0xC5 || ip[0] == 0xC4) {  // AVX (VEX prefix): the decoder does not know these; register and memory forms
            int p = ip[0] == 0xC5 ? 2 : 3, map = ip[0] == 0xC5 ? 1 : (ip[1] & 0x1F), vl = p + 2;
            uint8_t op = ip[p], modrm = ip[p + 1];
            int mod = modrm >> 6, rm = modrm & 7;
            if (map == 1 && op == 0x77) vl = p + 1;  // vzeroupper: no operand byte
            else {
                if (mod != 3 && rm == 4) { if (mod == 0 && (ip[vl] & 7) == 5) vl += 4; vl++; }
                if (mod == 0 && rm == 5) { slog("SKIP %s: unsupported rip-relative AVX at +%d", T[i].name, stolen); return 0; }
                if (mod == 1) vl += 1; else if (mod == 2) vl += 4;
                if (map == 3 || (map == 1 && ((op >= 0x70 && op <= 0x73) || op == 0xC2 || op == 0xC4 || op == 0xC5 || op == 0xC6))) vl++;
            }
            memcpy(buf + n, ip, vl); n += vl; stolen += vl;
            continue;
        }
        // A function that ends inside the bytes to move is too short for the jump: the next function would be hit.
        if (ip[0] == 0xC3 || ip[0] == 0xC2 || ip[0] == 0xCC) { slog("SKIP %s: function ends at +%d", T[i].name, stolen); return 0; }
        unsigned len = hde64_disasm(ip, &hs);
        if (len == 0 || (hs.flags & F_ERROR)) { slog("SKIP %s: decode error at +%d", T[i].name, stolen); return 0; }
        if ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5) {
            if (len == 7 && ip[0] == 0x80 && ip[1] == 0x3D) {
                int32_t d; memcpy(&d, ip + 2, 4);
                uint64_t abs = (uint64_t)(ip + 7) + (int64_t)d;
                buf[n++] = 0x50;
                buf[n++] = 0x48; buf[n++] = 0xB8; memcpy(buf + n, &abs, 8); n += 8;
                buf[n++] = 0x80; buf[n++] = 0x38; buf[n++] = ip[6];
                buf[n++] = 0x58;
            } else { slog("SKIP %s: unsupported rip-relative at +%d", T[i].name, stolen); return 0; }
        } else if (len == 6 && ip[0] == 0x0F && (ip[1] & 0xF0) == 0x80) {
            // jcc rel32: inverted short jcc over an absolute jump to the original target
            int32_t d; memcpy(&d, ip + 2, 4);
            buf[n++] = 0x70 | ((ip[1] & 0x0F) ^ 1); buf[n++] = 14;
            emit_jmp_abs(buf, &n, (uint64_t)(ip + 6) + (int64_t)d);
        } else if (hs.flags & F_RELATIVE) {
            slog("SKIP %s: relative branch at +%d", T[i].name, stolen); return 0;
        } else {
            memcpy(buf + n, ip, len); n += len;
        }
        stolen += len;
    }
    emit_jmp_abs(buf, &n, (uint64_t)(fn + stolen));
    if (g_stub_used + n > 0x4000) { slog("ERROR stub page full"); return 0; }
    uint8_t *stub = g_stub_page + g_stub_used;
    memcpy(stub, buf, n);
    g_stub_used += (n + 15) & ~15;
    *orig = stub;
    uint8_t patch[32];
    int pn = 0;
    emit_jmp_abs(patch, &pn, (uint64_t)hook);
    while (pn < stolen) patch[pn++] = 0x90;
    sceKernelMprotect(fn, stolen, VM_PROT_ALL);
    memcpy(fn, patch, stolen);
    char sb[3 * 40 + 1];
    hexbytes(sb, stub, n > 40 ? 40 : n);
    slog("HOOK %s stolen=%d stub=%p [%s]", T[i].name, stolen, stub, sb);
    return 1;
}

static int patch_enable_custom(void) {
    uint8_t *fn = AT(T[T_GET_ENABLE_CUSTOM].rva);
    static const uint8_t code[3] = { 0xB0, 0x01, 0xC3 }; // mov al, 1; ret
    sceKernelMprotect(fn, sizeof(code), VM_PROT_ALL);
    memcpy(fn, code, sizeof(code));
    slog("PATCH %s -> mov al,1; ret", T[T_GET_ENABLE_CUSTOM].name);
    return 1;
}

// ---------------------------------------------------------------- game objects

typedef void (*EsUpdate_t)(void *self, const MethodInfo *mi);

static Il2CppClass *find_class_any(const char *full) {
    char ns[128] = "", name[128];
    const char *dot = strrchr(full, '.');
    if (dot) { snprintf(ns, sizeof(ns), "%.*s", (int)(dot - full), full); snprintf(name, sizeof(name), "%s", dot + 1); }
    else snprintf(name, sizeof(name), "%s", full);
    size_t na = 0;
    const Il2CppAssembly **as = p_domain_get_assemblies(p_domain_get(), &na);
    for (size_t i = 0; i < na; i++) {
        const Il2CppImage *img = p_assembly_get_image(as[i]);
        Il2CppClass *k = img ? p_class_from_name(img, ns, name) : NULL;
        if (k) return k;
    }
    return NULL;
}

static void *objects_of(Il2CppClass *k) {
    void *type = p_type_get_object(p_class_get_type(k));
    void *args[1] = { type };
    return invoke("Resources.FindObjectsOfTypeAll", m_FindObjectsOfTypeAll, NULL, args);
}

static Il2CppObject *call0(void *obj, const char *method) {
    const MethodInfo *m = obj ? p_class_get_method_from_name(p_object_get_class(obj), method, 0) : NULL;
    return m ? invoke(method, m, obj, NULL) : NULL;
}
static bool call0_bool(void *obj, const char *method) {
    Il2CppObject *r = call0(obj, method);
    return r && *(uint8_t *)((char *)r + 0x10);
}
static void obj_name(void *obj, char *out, int cap) { str_to_utf8(call0(obj, "get_name"), out, cap); }
static bool comp_active(void *comp) {
    void *go = call0(comp, "get_gameObject");
    return go && call0_bool(go, "get_activeInHierarchy");
}

// Forces the clean-up the game does at a scene change (see hk_AtscUpdate).
static void song_cleanup(void) {
    Il2CppClass *gc = find_class_any("System.GC"), *res = find_class_any("UnityEngine.Resources");
    const MethodInfo *collect = gc ? p_class_get_method_from_name(gc, "Collect", 0) : NULL;
    const MethodInfo *unload = res ? p_class_get_method_from_name(res, "UnloadUnusedAssets", 0) : NULL;
    if (collect) invoke("GC.Collect", collect, NULL, NULL);
    if (unload) invoke("Resources.UnloadUnusedAssets", unload, NULL, NULL);
}

// The player's origin while a player track moves it (set every frame by tk_frame), and its rest position.
static void *g_player_origin; static unsigned g_player_origin_tick; static float g_player_origin_base[3];

// Characters the game's fonts do not have (Japanese, Chinese, Korean, Cyrillic, ... in song names): a font file is
// loaded as a dynamic TextMesh Pro font asset and put on the list of fallback fonts of the text library, which every
// text of the game uses when its own font lacks a character.
// ASSUMED until seen on the console: the Unity player can make a Font from a file path and the text library can make
//   a font asset from it at run time.
static int g_fonts_added;
static bool font_add(const char *path) {
    Il2CppClass *kf = find_class_any("UnityEngine.Font"), *ka = find_class_any("TMPro.TMP_FontAsset"), *ks = find_class_any("TMPro.TMP_Settings");
    if (!kf || !ka || !ks) { slog("font: classes not found (Font %p, TMP_FontAsset %p, TMP_Settings %p)", kf, ka, ks); return false; }
    const MethodInfo *m_from = p_class_get_method_from_name(kf, "Internal_CreateFontFromPath", 2);
    const MethodInfo *m_asset = p_class_get_method_from_name(ka, "CreateFontAsset", 1);
    const MethodInfo *m_list = p_class_get_method_from_name(ks, "get_fallbackFontAssets", 0);
    if (!m_from || !m_asset || !m_list) { slog("font: methods not found (%p %p %p)", m_from, m_asset, m_list); return false; }
    int fd = sceKernelOpen(path, K_O_RDONLY, 0);
    if (fd < 0) { slog("font: cannot open %s (%#x)", path, fd); return false; }
    sceKernelClose(fd);
    // The text library asks Shader.Find for its shader when it makes a font asset; Shader.Find does not see the
    // shaders of this build (seen with the Chroma geometry shaders), so the library's own reference is filled in
    // from the loaded shaders first.
    Il2CppClass *ku = find_class_any("TMPro.ShaderUtilities"), *ksh = find_class_any("UnityEngine.Shader");
    FieldInfo *f_sdf = ku ? p_class_get_field_from_name(ku, "k_ShaderRef_MobileSDF") : NULL;
    void *have = NULL;
    if (f_sdf) p_field_static_get_value(f_sdf, &have);
    if (f_sdf && !have && ksh) {
        void *arr = objects_of(ksh);
        for (uintptr_t i = 0; arr && i < arr_len(arr); i++) {
            void *one = arr_data(arr)[i]; char nm[96];
            if (!one) continue;
            obj_name(one, nm, sizeof(nm));
            if (!strcmp(nm, "TextMeshPro/Mobile/Distance Field")) { p_gchandle_new(one, false); p_field_static_set_value(f_sdf, one); have = one; break; }
        }
        slog("font: text shader reference %s", have ? "filled in" : "NOT FOUND");
    }
    void *font = p_object_new(kf);
    if (!font) return false;
    void *a2[2] = { font, p_string_new(path) };
    invoke("Font.Internal_CreateFontFromPath", m_from, NULL, a2);
    p_gchandle_new(font, false);
    void *a1[1] = { font };
    void *asset = invoke("TMP_FontAsset.CreateFontAsset", m_asset, NULL, a1);
    if (!asset) { slog("font: no font asset made from %s", path); return false; }
    p_gchandle_new(asset, false);
    void *list = invoke("TMP_Settings.get_fallbackFontAssets", m_list, NULL, NULL);
    if (!list) { slog("font: the text library has no list of fallback fonts"); return false; }
    const MethodInfo *m_add = p_class_get_method_from_name(p_object_get_class(list), "Add", 1);
    void *aa[1] = { asset };
    if (m_add) invoke("List.Add", m_add, list, aa);
    g_fonts_added++;
    slog("font: %s added as fallback font %d (font %p, asset %p, list now %d long)", path, g_fonts_added, font, asset,
         *(int32_t *)((char *)list + 0x18));
    return true;
}
// The game's font (Teko) has a low line: ascent 0.96 of the point size. The fonts with other scripts have more:
// the game's own Japanese, Korean and Chinese fonts 1.16, the added Noto fonts 1.07 to 1.16. A line with one of
// their characters is then higher than the field of the text, and a text that cuts its overflow (the song name in
// the level list) shows nothing at all (SEEN: a song with a katakana name had an empty name). The ascent line of
// every such font is lowered to the game font's; the characters keep their place, only the line height changes.
static void fonts_lower_lines(void) {
    Il2CppClass *ka = find_class_any("TMPro.TMP_FontAsset"), *kfi = find_class_any("UnityEngine.TextCore.FaceInfo");
    FieldInfo *f_face = ka ? p_class_get_field_from_name(ka, "m_FaceInfo") : NULL;
    FieldInfo *f_pt = kfi ? p_class_get_field_from_name(kfi, "m_PointSize") : NULL, *f_as = kfi ? p_class_get_field_from_name(kfi, "m_AscentLine") : NULL;
    void *all = ka ? objects_of(ka) : NULL;
    if (!f_face || !f_pt || !f_as || !all) { slog("font: face fields not found (%p %p %p), line heights unchanged", f_face, f_pt, f_as); return; }
    int n = 0;
    for (uintptr_t i = 0; i < arr_len(all); i++) {
        void *fa = arr_data(all)[i];
        if (!fa) continue;
        // a struct inside an object: the field offsets of the struct count from its boxed form, hence - 0x10
        char *face = (char *)fa + p_field_get_offset(f_face);
        int32_t pt = *(int32_t *)(face + p_field_get_offset(f_pt) - 0x10);
        float *ascent = (float *)(face + p_field_get_offset(f_as) - 0x10);
        if (pt > 0 && *ascent > (float)pt) { *ascent = (float)pt * 0.95f; n++; }
    }
    slog("font: ascent line lowered in %d of %d font assets", n, (int)arr_len(all));
}
// At start: every .ttf and .otf file in /data/BeatSaberCustomSongs/fonts becomes a fallback font, in the order of
// the file names (so NotoSans-Regular comes before NotoSansCJKjp-Regular). No folder or no files: nothing happens.
#define FONTS_DIR "/data/BeatSaberCustomSongs/fonts"
static void fonts_auto(void) {
    int fd = sceKernelOpen(FONTS_DIR, K_O_RDONLY | K_O_DIRECTORY, 0);
    if (fd < 0) return;
    enum { MAXF = 8 };
    static char names[MAXF][96]; int n = 0;
    char buf[4096]; int r;
    while ((r = sceKernelGetdents(fd, buf, sizeof(buf))) > 0) {
        for (int off = 0; off < r;) {
            uint16_t reclen = *(uint16_t *)(buf + off + 4);
            uint8_t namlen = *(uint8_t *)(buf + off + 7);
            const char *nm = buf + off + 8;
            off += reclen ? reclen : r;
            if (namlen < 5 || namlen >= 96 || n >= MAXF) continue;
            if (memcmp(nm + namlen - 4, ".ttf", 4) && memcmp(nm + namlen - 4, ".otf", 4)) continue;
            memcpy(names[n], nm, namlen); names[n][namlen] = 0; n++;
        }
    }
    sceKernelClose(fd);
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) if (strcmp(names[b], names[a]) < 0) { char t[96]; memcpy(t, names[a], 96); memcpy(names[a], names[b], 96); memcpy(names[b], t, 96); }
    for (int i = 0; i < n; i++) { char path[256]; snprintf(path, sizeof(path), FONTS_DIR "/%s", names[i]); font_add(path); }
}
// EventSystem.Update runs on the game's main thread in every menu frame: the place to load the fonts once.
static EsUpdate_t o_EsUpdate;
// The level detail panel looks the selected level up in the model's repositories before the first load or check
// call, which is where the custom levels are registered: the first custom level selected after a game start then
// showed "!Not Defined!" for name and author and no cover (SEEN). So the levels are also registered from the menu:
// about twice a second, the model is taken from the detail view and the levels are added when they are missing
// (the model makes new repositories when it reloads its packs).
static void inject_from_menu(void) {
    static int tick; static void *model;
    if (++tick % 30) return;
    struct songlist *sl = g_songs;
    if (!sl || sl->n <= 0) return;
    if (!model) {
        Il2CppClass *kv = find_class_any("StandardLevelDetailView");
        FieldInfo *f = kv ? p_class_get_field_from_name(kv, "_beatmapLevelsModel") : NULL;
        void *arr = f ? objects_of(kv) : NULL;
        for (uintptr_t i = 0; arr && i < arr_len(arr) && !model; i++)
            if (arr_data(arr)[i]) model = *(void **)((char *)arr_data(arr)[i] + p_field_get_offset(f));
        if (!model) return;
        p_gchandle_new(model, false);
        slog("menu: level model %p taken from the detail view", model);
    }
    void *id = S(sl->songs[0].levelId);
    void *loaded = *(void **)((char *)model + OFF_MODEL_ALL_LOADED), *existing = *(void **)((char *)model + OFF_MODEL_ALL_EXISTING);
    if (loaded && existing && ((RepoGet_t)AT(T[T_REPO_GET].rva))(loaded, id, NULL) && ((RepoGet_t)AT(T[T_REPO_GET].rva))(existing, id, NULL)) return;
    inject_levels(model, "menu");
}

static void hk_EsUpdate(void *self, const MethodInfo *mi) {
    static int frames;
    inject_from_menu();
    if (frames < 240 && ++frames == 240) { fonts_auto(); fonts_lower_lines(); }  // once, a few seconds after the first menu frame
    o_EsUpdate(self, mi);
}

// Frame pacing during a song: AudioTimeSyncController.Update runs once per rendered frame while a level
// is loaded. Every 5 s one line: frames, average and worst frame interval, frames over 12 ms / 20 ms / 40 ms.
static EsUpdate_t o_AtscUpdate;
static uint64_t g_ft_last, g_ft_window, g_ft_sum, g_ft_worst;
static int g_ft_n, g_ft_12, g_ft_20, g_ft_40;

static float g_song_len;
static bool g_song_cleaned;
static void hk_AtscUpdate(void *self, const MethodInfo *mi) {
    uint64_t now = sceKernelGetProcessTime();
    if (g_ft_last && now - g_ft_last < 1000000) {
        uint64_t d = now - g_ft_last;
        g_ft_sum += d; g_ft_n++;
        if (d > g_ft_worst) g_ft_worst = d;
        if (d > 12000) g_ft_12++;
        if (d > 20000) g_ft_20++;
        if (d > 40000) g_ft_40++;
    } else {
        g_ft_window = now; g_ft_sum = g_ft_worst = 0; g_ft_n = g_ft_12 = g_ft_20 = g_ft_40 = 0;
        g_pf_win_tsc = pf_tsc(); g_pf_upd_tsc = g_pf_init_tsc = g_pf_init_worst = 0; g_pf_upd_n = g_pf_init_n = g_pf_early = 0;
        slog("song frames: first Update (song time %.1f s)", (double)*(float *)((char *)self + OFF_ATSC_SONG_TIME));
        g_song_len = 0; g_song_cleaned = false;
    }
    // Workaround: the full Mapping Extensions test map crashed the game at the scene change after the song
    // (the asset clean-up met an object with a null class), 5 times of 5. With one forced collection shortly
    // before the end it did not, 2 times of 2. The cause is not known. The hitch (about 80 ms) falls in the
    // last second and a half of the song.
    float song_time = *(float *)((char *)self + OFF_ATSC_SONG_TIME);
    g_song_time = song_time;
    tk_frame();
    if (g_song_len <= 0 && song_time > 1) {
        Il2CppObject *len = call0(self, "get_songLength");
        g_song_len = len ? *(float *)((char *)len + 0x10) : -1;
        slog("song length %.1f s", (double)g_song_len);
    }
    if (!g_song_cleaned && g_song_len > 5 && song_time > g_song_len - 1.5f) {
        g_song_cleaned = true;
        slog("end of song clean-up at %.1f s", (double)song_time);
        song_cleanup();
    }
    g_ft_last = now;
    if (now - g_ft_window >= 5000000 && g_ft_n) {
        slog("song frames: t=%.0f s  %d frames  avg %.2f ms  worst %.1f ms  >12ms %d  >20ms %d  >40ms %d",
             (double)*(float *)((char *)self + OFF_ATSC_SONG_TIME), g_ft_n, (double)g_ft_sum / g_ft_n / 1000.0,
             (double)g_ft_worst / 1000.0, g_ft_12, g_ft_20, g_ft_40);
        uint64_t tsc = pf_tsc();
        if ((g_pf_upd_n || g_pf_init_n) && tsc > g_pf_win_tsc) {
            double us = (double)(now - g_ft_window) / (double)(tsc - g_pf_win_tsc);  // microseconds per tick
            slog("walls: t=%.0f s  %.0f alive per frame  update %.2f ms per frame  %u spawned  init %.3f ms each, worst %.2f ms  "
                 "%u ended early  perf %u  %.0f hidden per frame", (double)*(float *)((char *)self + OFF_ATSC_SONG_TIME), (double)g_pf_upd_n / g_ft_n,
                 g_pf_upd_tsc * us / g_ft_n / 1000.0, g_pf_init_n, g_pf_init_n ? g_pf_init_tsc * us / g_pf_init_n / 1000.0 : 0,
                 g_pf_init_worst * us / 1000.0, g_pf_early, g_perf, (double)g_an_hidden / g_ft_n);
            g_an_hidden = 0;
            slog("wall managers: t=%.0f s  per frame: saber sparkles %.2f ms, head interaction %.2f ms, haptics %.2f ms",
                 (double)*(float *)((char *)self + OFF_ATSC_SONG_TIME), g_pf_mgr[0] * us / g_ft_n / 1000.0, g_pf_mgr[1] * us / g_ft_n / 1000.0,
                 g_pf_mgr[2] * us / g_ft_n / 1000.0);
        }
        g_pf_mgr[0] = g_pf_mgr[1] = g_pf_mgr[2] = 0;
        g_pf_win_tsc = tsc; g_pf_upd_tsc = g_pf_init_tsc = g_pf_init_worst = 0; g_pf_upd_n = g_pf_init_n = g_pf_early = 0;
        g_ft_window = now; g_ft_sum = g_ft_worst = 0; g_ft_n = g_ft_12 = g_ft_20 = g_ft_40 = 0;
    }
    o_AtscUpdate(self, mi);
    // the time the game's objects use in this frame (their updates run after this one): without it every
    // animation of the plugin is one frame behind the game's own movement (MEASURED against the PC)
    g_song_time = *(float *)((char *)self + OFF_ATSC_SONG_TIME);
}

// ---------------------------------------------------------------- setup

// ---- Mapping Extensions ----
// Port of the PC mod Mapping Extensions (MIT, Copyright (c) 2019 Kyle1413,
// https://github.com/Kylemc1413/MappingExtensions) to Beat Saber PS4 2.04. The game compiles the small
// helpers the PC mod patches into their callers, so the hooks sit one level higher: the converters of
// the map loader (which clamp out-of-range values), the time-row processor (which indexes an array
// with the line index, unchecked) and the functions that compute where an object spawns.
// Not ported: mirrored maps (left-handed mode), arcs and chains, 360-degree rotation events.
#define ME_I(o, off) (*(int32_t *)((char *)(o) + (off)))
#define ME_F(o, off) (*(float *)((char *)(o) + (off)))
static const float kLane = 0.6f, kBaseY = 0.25f, kUpperY = 0.85f, kTopY = 1.45f, kObstYOffset = -0.15f;
static unsigned g_me_notes, g_me_walls;

static bool me_precise(int v) { return v >= 1000 || v <= -1000; }
static bool me_layer_special(int v) { return v > 2 || v < 0; }
// Sideways distance of a line from the centre, in metres.
static float me_x(void *md, int line) {
    float num = -(ME_I(md, MD_LINES) - 1) * 0.5f;
    if (!me_precise(line)) return (num + line) * kLane;
    if (line <= -1000) line += 2000;
    return num + line * kLane / 1000;
}
static float game_y(int layer) { return layer == 0 ? kBaseY : layer == 1 ? kUpperY : kTopY; }
static float me_y(int layer) {
    const float delta = kTopY - kUpperY;
    if (me_precise(layer)) return kUpperY - delta - delta + layer * delta / 1000;
    if (me_layer_special(layer)) return kUpperY - delta + layer * delta;
    return game_y(layer);
}
static float game_high(void *md, int layer) { return ME_F(md, layer == 0 ? MD_BASE_Y : layer == 1 ? MD_UPPER_Y : MD_TOP_Y); }
static float me_high(void *md, int layer) {
    float upper = ME_F(md, MD_UPPER_Y), delta = ME_F(md, MD_TOP_Y) - upper;
    if (me_precise(layer)) return upper - delta - delta + layer * delta / 1000;
    if (me_layer_special(layer)) return upper - delta + layer * delta;
    return game_high(md, layer);
}

typedef float *(*SpawnData_t)(float *ret, void *md, void *data, void *mi);
static SpawnData_t o_MeNoteSpawn, o_MeObstSpawn;

// The game indexes arrays with the line index, the line layer and the wall width, without bounds checks
// (the time-row processor and the wall merger are two known places; a search did not find them all, and
// maps crashed the game with damaged memory). So the objects the game sees always hold values inside the
// grid, and the real Mapping Extensions values live in this table, keyed by the object. Only the two
// functions that compute spawn positions read it.
struct me_entry { void *key; int32_t line, layer, width, height; float beat; bool live; };  // beat: of the object, checked on lookup
enum { ME_SLOTS = 1 << 17 };
static struct me_entry g_me_tab[ME_SLOTS];
static unsigned g_me_count, g_me_hits, g_me_full;
static volatile bool g_me_spawned;
static unsigned me_slot(void *key) { return (unsigned)(((uintptr_t)key >> 4) * 2654435761u) & (ME_SLOTS - 1); }
// A new level starts to load after objects of the previous one were spawned: the old entries are stale.
static void me_tab_touch(void) {
    if (!g_me_spawned) return;
    slog("ME table: previous level had %u entries, %u spawn lookups hit, %u not stored", g_me_count, g_me_hits, g_me_full);
    memset(g_me_tab, 0, sizeof(g_me_tab));
    g_me_count = g_me_hits = g_me_full = 0; g_me_notes = g_me_walls = 0;
    g_me_spawned = false;
}
static void me_tab_put(void *key, int line, int layer, int width, int height) {
    if (g_me_count >= ME_SLOTS / 4 * 3) { g_me_full++; return; }
    unsigned i = me_slot(key);
    while (g_me_tab[i].key && g_me_tab[i].key != key) i = (i + 1) & (ME_SLOTS - 1);
    if (!g_me_tab[i].key) g_me_count++;
    g_me_tab[i] = (struct me_entry){ key, line, layer, width, height, ME_F(key, NX_OBJ_BEAT), true };
}
static const struct me_entry *me_tab_get(void *key) {
    if (!g_me_count) return NULL;
    for (unsigned i = me_slot(key); g_me_tab[i].key; i = (i + 1) & (ME_SLOTS - 1))
        if (g_me_tab[i].key == key)  // the game frees copies: the address can belong to another object now
            return g_me_tab[i].live && g_me_tab[i].beat == ME_F(key, NX_OBJ_BEAT) ? &g_me_tab[i] : NULL;
    return NULL;
}
// A copy of an ordinary object must not keep the entry of a dead object that had its address before.
static void me_tab_drop(void *key) {
    if (!g_me_count) return;
    for (unsigned i = me_slot(key); g_me_tab[i].key; i = (i + 1) & (ME_SLOTS - 1))
        if (g_me_tab[i].key == key) { g_me_tab[i].live = false; return; }
}
static int me_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// Nearest line of the grid (0..3) for a Mapping Extensions line value.
static int me_grid_line(int line) {
    if (!me_precise(line)) return me_clamp(line, 0, 3);
    if (line <= -1000) line += 2000;
    // me_x: metres from the centre = -1.5 + line * 0.6 / 1000; grid line g sits at (g - 1.5) * 0.6
    float g = (-1.5f + line * kLane / 1000) / kLane + 1.5f;
    return me_clamp((int)(g + 0.5f), 0, 3);
}
static int me_grid_layer(int layer) {
    if (!me_precise(layer)) return me_clamp(layer, 0, 2);
    return me_clamp((int)((layer <= -1000 ? layer + 2000 : layer) / 1000.0f - 1 + 0.5f), 0, 2);
}

// NoteSpawnData: moveStartOffset, moveEndOffset, jumpEndOffset (3 floats each), gravityBase.
static float *hk_MeNoteSpawn(float *ret, void *md, void *note, void *mi) {
    o_MeNoteSpawn(ret, md, note, mi);
    g_me_spawned = true;
    const struct me_entry *e = md && note ? me_tab_get(note) : NULL;
    if (!e) { nx_note_spawn(ret, md, note); return ret; }
    g_me_hits++;
    const float *right = &ME_F(md, MD_RIGHT);
    float x = me_x(md, e->line), x0 = me_x(md, ME_I(note, ND_LINE));
    // Sideways: the real line replaces the grid line. Height before the jump stays as the game computed it.
    for (int k = 0; k < 3; k++) { ret[k * 3] = right[0] * x; ret[k * 3 + 1] += right[1] * (x - x0); ret[k * 3 + 2] = right[2] * x; }
    ret[9] += me_high(md, e->layer) - game_high(md, ME_I(note, ND_LAYER));
    if (g_me_notes++ < 5) slog("ME note: line %d layer %d (grid %d %d) -> x %.3f gravity base %.3f", e->line, e->layer,
                               ME_I(note, ND_LINE), ME_I(note, ND_LAYER), x, ret[9]);
    nx_note_spawn(ret, md, note);
    return ret;
}
static float me_jump_offset_y(void *md) {
    static void *provider; static float value; static uint64_t at;
    void *p = *(void **)((char *)md + MD_JUMP_OFFSET);
    uint64_t now = sceKernelGetProcessTime();
    if (p && p != provider) {  // EXPERIMENT: read once per level, no periodic refresh
        Il2CppObject *r = call0(p, "get_jumpOffsetY");
        if (!r) r = call0(p, "IJumpOffsetYProvider.get_jumpOffsetY");
        value = r ? ME_F(r, 0x10) : 0;
        if (p != provider) slog("ME jump offset y: %.3f (%s)", value, r ? "read" : "NOT READ");
        provider = p; at = now;
    }
    return value;
}

// ObstacleSpawnData: moveOffset (3 floats), obstacleWidth, obstacleHeight.
static float *hk_MeObstSpawn(float *ret, void *md, void *obst, void *mi) {
    o_MeObstSpawn(ret, md, obst, mi);
    g_me_spawned = true;
    const struct me_entry *e = md && obst ? me_tab_get(obst) : NULL;
    if (!e) { nx_obst_spawn(ret, md, obst); return ret; }
    g_me_hits++;
    int line = e->line, layer = e->layer, w = e->width, h = e->height;
    bool hs = me_precise(h);  // plain heights 1..5 are ordinary version 3 walls
    const float *right = &ME_F(md, MD_RIGHT);
    float width = me_precise(w) ? ((w <= -1000 ? w + 2000 : w) - 1000) / 1000.0f * kLane : w * kLane;
    float x = me_x(md, line), y = ret[1];
    if (me_layer_special(layer)) {
        y = me_y(layer) + kObstYOffset + me_jump_offset_y(md);
        if (y < ME_F(md, MD_OBST_MIN_Y)) y = ME_F(md, MD_OBST_MIN_Y);
    }
    float height;
    if (hs) height = (h <= -1000 ? (h + 2000) / 1000.0f : (h - 1000) / 1000.0f) * kLane;
    else { height = h * kLane; float room = ME_F(md, MD_OBST_TOP_Y) - y; if (height > room) height = room; }
    ret[0] = right[0] * x + (width - kLane) * 0.5f; ret[1] = y; ret[2] = right[2] * x; ret[3] = width; ret[4] = height;
    if (g_me_walls++ < 5) slog("ME wall: line %d layer %d width %d height %d -> x %.3f y %.3f w %.3f h %.3f", line, layer, w, h, ret[0], y, width, height);
    nx_obst_spawn(ret, md, obst);
    return ret;
}

static bool is_class(void *obj, const char *name, Il2CppClass **cache) {
    Il2CppClass *k = obj ? p_object_get_class(obj) : NULL;
    if (!k) return false;
    if (*cache) return k == *cache;
    if (strcmp(p_class_get_name(k), name) != 0) return false;
    *cache = k;
    return true;
}
static Il2CppClass *g_k_note, *g_k_obst;
static float g_song_time;
#include "customdata.c"

// After the loader converted a note: keep grid values in the object, the real ones in the table.
static void me_fix_note(void *note, int line, int layer, int dir, bool has_dir) {
    me_tab_touch();
    if (!is_class(note, "NoteData", &g_k_note)) return;
    if (line < 0 || line > 3 || me_layer_special(layer)) {
        me_tab_put(note, line, layer, 0, 0);
        int gl = me_grid_line(line), gy = me_grid_layer(layer);
        ME_I(note, ND_LINE) = gl; ME_I(note, ND_FLIP_LINE) = gl;
        ME_I(note, ND_LAYER) = gy; ME_I(note, ND_BEFORE_JUMP) = gy;
    }
    if (!has_dir) return;
    // The game has a native angle offset per note: direction "down" plus the angle gives any cut angle.
    if (dir >= 1000 && dir <= 1360) { ME_I(note, ND_CUTDIR) = 1; ME_F(note, ND_ANGLE) += 1000 - dir; }
    else if (dir >= 2000 && dir <= 2360) { ME_I(note, ND_CUTDIR) = 8; ME_F(note, ND_ANGLE) += 2000 - dir; }
}
typedef void *(*Convert_t)(void *self, void *save, void *mi);
static Convert_t o_MeV2Note, o_MeV2Obst, o_MeV3Note, o_MeV3Bomb, o_MeV3Obst;
static void *hk_MeV2Note(void *self, void *save, void *mi) {
    void *r = o_MeV2Note(self, save, mi);
    if (r && save) me_fix_note(r, ME_I(save, NX_V2N_LINE), ME_I(save, NX_V2N_LAYER), ME_I(save, NX_V2N_DIR), true);
    nx_converted(r, save);
    return r;
}
static void *hk_MeV3Note(void *self, void *save, void *mi) {
    void *r = o_MeV3Note(self, save, mi);
    if (r && save) me_fix_note(r, ME_I(save, NX_V3N_X), ME_I(save, NX_V3N_Y), ME_I(save, NX_V3N_DIR), true);
    nx_converted(r, save);
    return r;
}
static void *hk_MeV3Bomb(void *self, void *save, void *mi) {
    void *r = o_MeV3Bomb(self, save, mi);
    if (r && save) me_fix_note(r, ME_I(save, NX_V3B_X), ME_I(save, NX_V3B_Y), 0, false);
    nx_converted(r, save);
    return r;
}
// After the loader converted a wall. `layer` and `height` are the game's own values unless the map gave
// Mapping Extensions ones.
static void me_fix_obst(void *r, int line, int layer, int width, int height) {
    bool special = line < 0 || line > 3 || me_layer_special(layer) || width < 1 || me_precise(width) || me_precise(height);
    if (!special) return;  // an ordinary wall: the game's own values stay
    int gl = me_grid_line(line);
    me_tab_put(r, line, layer, width, height);
    ME_I(r, OD_LINE) = gl;
    ME_I(r, OD_LAYER) = me_grid_layer(layer);
    ME_I(r, OD_HEIGHT) = me_precise(height) ? 1 : me_clamp(height, 1, 5);
    ME_I(r, OD_WIDTH) = me_precise(width) ? 1 : me_clamp(width, 1, 4 - gl);
}
static void *hk_MeV2Obst(void *self, void *save, void *mi) {
    void *r = o_MeV2Obst(self, save, mi);
    me_tab_touch();
    if (!r || !save || !is_class(r, "ObstacleData", &g_k_obst)) return r;
    int type = ME_I(save, NX_V2O_TYPE), layer = ME_I(r, OD_LAYER), height = ME_I(r, OD_HEIGHT);
    if (type >= 1000 && type <= 4005000) {
        int h, start = 0;
        if (type >= 4001) { type -= 4001; h = type / 1000; start = type % 1000; }
        else h = type - 1000;
        height = (int)(h / 1000.0f * 5 * 1000 + 1000);
        layer = (int)(start / 750.0f * 5 * 1000 + 1334);
    }
    me_fix_obst(r, ME_I(save, NX_V2O_LINE), layer, ME_I(save, NX_V2O_WIDTH), height);
    nx_converted(r, save);
    return r;
}
static void *hk_MeV3Obst(void *self, void *save, void *mi) {
    void *r = o_MeV3Obst(self, save, mi);
    me_tab_touch();
    if (!r || !save || !is_class(r, "ObstacleData", &g_k_obst)) return r;
    me_fix_obst(r, ME_I(save, NX_V3O_X), ME_I(save, NX_V3O_Y), ME_I(save, NX_V3O_W), ME_I(save, NX_V3O_H));
    nx_converted(r, save);
    return r;
}
// The game spawns copies of the loaded objects: a copy inherits the table entry of its source.
typedef void *(*Copy_t)(void *self, void *a, void *b, void *c, void *d, void *e);
static Copy_t o_MeNoteCopy, o_MeNoteCopyWith, o_MeObstCopy;
static void *me_copied(void *src, void *copy) {
    nx_copied(src, copy);
    const struct me_entry *e = src && copy && copy != src ? me_tab_get(src) : NULL;
    if (e) { struct me_entry v = *e; me_tab_put(copy, v.line, v.layer, v.width, v.height); }
    else if (copy && copy != src) me_tab_drop(copy);
    return copy;
}
static void *hk_MeNoteCopy(void *self, void *a, void *b, void *c, void *d, void *e) { return me_copied(self, o_MeNoteCopy(self, a, b, c, d, e)); }
static void *hk_MeObstCopy(void *self, void *a, void *b, void *c, void *d, void *e) { return me_copied(self, o_MeObstCopy(self, a, b, c, d, e)); }

// The game merges walls that follow each other in one line. Mapping Extensions walls stay as they are.
static Convert_t o_MeObstMerge;
static void *hk_MeObstMerge(void *closure, void *item, void *mi) {
    if (item && (me_tab_get(item) || nx_tab_get(item))) return item;
    return o_MeObstMerge(closure, item, mi);
}

// The asset clean-up walks every managed object. It crashed on a reference to memory whose class pointer is 0.
// This hook skips such a reference and logs the field that holds it (the caller keeps the field in r12 and the
// owner in r13).
static void (*o_Liveness)(void *obj, void *state);
static int g_live_bad;
static int ptr_ok(const void *p) { return (uintptr_t)p > 0x100000 && (uintptr_t)p < 0x800000000000ull && ((uintptr_t)p & 7) == 0; }
static const char *class_name_of(void *k) {
    const char *n = ptr_ok(k) ? *(const char **)((char *)k + 0x10) : NULL;
    return ptr_ok((void *)((uintptr_t)n & ~7ull)) ? n : "?";
}
static void hk_Liveness(void *obj, void *state) {
    void *field, *owner;
    __asm__ volatile("mov %%r12, %0\n mov %%r13, %1" : "=r"(field), "=r"(owner));
    if (obj && *(uintptr_t *)obj == 0) {
        if (g_live_bad++ < 40) {
            const char *fname = "?"; void *parent = NULL; int off = -1; void *ok = NULL;
            if (ptr_ok(field)) {
                fname = *(const char **)field; parent = *(void **)((char *)field + 0x10); off = *(int32_t *)((char *)field + 0x18);
                if (!ptr_ok((void *)((uintptr_t)fname & ~7ull))) fname = "?";
            }
            if (ptr_ok(owner)) ok = (void *)(*(uintptr_t *)owner & ~1ull);
            slog("LIVENESS: null-class object %p skipped; field '%s' offset 0x%x of class %s; owner %p class %s; words %lx %lx %lx %lx",
                 obj, fname, off, class_name_of(parent), owner, class_name_of(ok),
                 ((uintptr_t *)obj)[1], ((uintptr_t *)obj)[2], ((uintptr_t *)obj)[3], ((uintptr_t *)obj)[4]);
        }
        return;
    }
    o_Liveness(obj, state);
}

static void install_mapping_extensions(void) {
    if (check_target(T_LIVENESS)) slog("liveness hook: %d", detour(T_LIVENESS, (void *)hk_Liveness, (void **)&o_Liveness));
    static const int ids[] = { T_ME_NOTE_SPAWN, T_ME_OBST_SPAWN, T_ME_ROW_FINISH, T_ME_V2_NOTE, T_ME_V2_OBST, T_ME_V3_NOTE,
                               T_ME_V3_BOMB, T_ME_V3_OBST, T_ME_OBST_MERGE };
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        if (!check_target(ids[i])) { slog("Mapping Extensions: OFF (game code differs)"); return; }
    int n = 0;
    n += detour(T_ME_NOTE_SPAWN, (void *)hk_MeNoteSpawn, (void **)&o_MeNoteSpawn);
    n += detour(T_ME_OBST_SPAWN, (void *)hk_MeObstSpawn, (void **)&o_MeObstSpawn);
    n += detour(T_ME_V2_NOTE, (void *)hk_MeV2Note, (void **)&o_MeV2Note);
    n += detour(T_ME_V2_OBST, (void *)hk_MeV2Obst, (void **)&o_MeV2Obst);
    n += detour(T_ME_V3_NOTE, (void *)hk_MeV3Note, (void **)&o_MeV3Note);
    n += detour(T_ME_V3_BOMB, (void *)hk_MeV3Bomb, (void **)&o_MeV3Bomb);
    n += detour(T_ME_V3_OBST, (void *)hk_MeV3Obst, (void **)&o_MeV3Obst);
    n += detour(T_ME_OBST_MERGE, (void *)hk_MeObstMerge, (void **)&o_MeObstMerge);
    static const int copies[] = { T_ME_NOTE_COPY, T_ME_OBST_COPY };
    for (int i = 0; i < 2; i++) if (!check_target(copies[i])) { slog("Mapping Extensions: copy hooks OFF"); return; }
    n += detour(T_ME_NOTE_COPY, (void *)hk_MeNoteCopy, (void **)&o_MeNoteCopy);
    n += detour(T_ME_OBST_COPY, (void *)hk_MeObstCopy, (void **)&o_MeObstCopy);
    slog("Mapping Extensions: %d/10 hooks", n);
}

// Crash handler: writes a report to the log and restarts the game, so a crash needs nobody at the console
// (without it the system closes the game and shows an error window). A crash in the first 60 seconds is
// left to the system, so a game that cannot start does not restart forever.
int sceKernelInstallExceptionHandler(int signal, void (*handler)(int, void *));
// After a fault the faulting thread never returns: it parks here, so the process stays alive and the system shows
// no error window. The plugin's own thread (setup_thread) then asks the system to start the game again and keeps
// asking.
// (History: one restart request made from inside the handler was refused with 0x80a10005 and the game died.)
static volatile int g_crashing, g_crashed;
static uintptr_t g_setup_thread;
static void crash_handler(int sig, void *context) {
    if (__sync_lock_test_and_set(&g_crashing, 1)) { for (;;) sceKernelUsleep(1000000); }  // a second faulting thread parks too
    char buf[2600];
    int n = snprintf(buf, sizeof(buf), "CRASH signal %d, game module at %p, uptime %llu s, context:", sig, (void *)AT(0),
                     (unsigned long long)(sceKernelGetProcessTime() / 1000000));
    const uint64_t *w = context;
    for (int i = 0; w && i < 64 && n < (int)sizeof(buf) - 20; i++) n += snprintf(buf + n, sizeof(buf) - n, " %llx", (unsigned long long)w[i]);
    slog("%s", buf);
    bool own = (uintptr_t)scePthreadSelf() == g_setup_thread;
    g_crashed = sceKernelGetProcessTime() > 60000000ull ? 1 : 2;  // 2: too early, no restart (no restart loop)
    slog("CRASH: thread parked, %s", g_crashed == 1 ? "restart requested" : "early crash: no restart");
    for (int t = 0; ; t++) {
        if (own && g_crashed == 1) {  // the fault is in the thread that would do the restart
            int r = sceSystemServiceLoadExec("/app0/eboot.bin", NULL);
            if (t < 5) slog("CRASH: sceSystemServiceLoadExec (own thread) returned %#x", r);
        }
        sceKernelUsleep(2000000);
    }
}
static void install_crash_handler(void) {
    for (int sig = 0; sig < 4; sig++) {
        static const int sigs[] = { 11, 10, 4, 8 };
        int r = sceKernelInstallExceptionHandler(sigs[sig], crash_handler);
        if (r) slog("crash handler for signal %d: %#x", sigs[sig], r);
    }
    slog("crash handler installed");
}

static int find_module(OrbisKernelModule *out_h, OrbisKernelModuleInfo *out_info) {
    OrbisKernelModule handles[256];
    size_t num = 0;
    if (sceKernelGetModuleList(handles, 256, &num) != 0) return 0;
    for (size_t i = 0; i < num && i < 256; i++) {
        OrbisKernelModuleInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(handles[i], &info) != 0) continue;
        if (strstr(info.name, MODULE_NAME)) { *out_h = handles[i]; *out_info = info; return 1; }
    }
    return 0;
}

static Il2CppClass *cls(const Il2CppImage *img, const char *ns, const char *name, int *bad) {
    Il2CppClass *k = img ? p_class_from_name(img, ns, name) : NULL;
    slog("%-4s class %s%s%s = %p", k ? "ok" : "BAD", ns, *ns ? "." : "", name, k);
    if (!k) (*bad)++;
    return k;
}

static const MethodInfo *meth(Il2CppClass *k, const char *name, int argc, int *bad) {
    const MethodInfo *m = k ? p_class_get_method_from_name(k, name, argc) : NULL;
    slog("%-4s method %s.%s/%d = %p", m ? "ok" : "BAD", k ? p_class_get_name(k) : "?", name, argc, m);
    if (!m) (*bad)++;
    return m;
}

static Il2CppClass *field_class(Il2CppClass *k, const char *field, int *bad) {
    FieldInfo *f = k ? p_class_get_field_from_name(k, field) : NULL;
    Il2CppClass *fc = f ? p_class_from_type(p_field_get_type(f)) : NULL;
    slog("%-4s field %s.%s offset %#zx class %p %s", fc ? "ok" : "BAD", k ? p_class_get_name(k) : "?", field,
         f ? p_field_get_offset(f) : 0, fc, fc ? p_class_get_name(fc) : "");
    if (!fc) (*bad)++;
    return fc;
}


// ---------------------------------------------------------------- addresses from names

static uint64_t g_text_size;  // size of the module's first segment (code and constants)

// Class for a dotted path "Namespace.Class.Nested": every split into namespace and class is tried in
// every assembly; the rest of the path names nested classes.
static Il2CppClass *class_by_path(const char *path) {
    char buf[256];
    size_t len = strlen(path), na = 0;
    if (len >= sizeof(buf)) return NULL;
    const Il2CppAssembly **as = p_domain_get_assemblies(p_domain_get(), &na);
    for (int cut = (int)len; cut >= 0; cut--) {  // cut: the namespace is path[0..cut), without its last dot
        if (cut != 0 && path[cut - 1] != '.') continue;
        memcpy(buf, path, len + 1);
        const char *ns = "";
        char *first = buf;
        if (cut > 0) { buf[cut - 1] = 0; ns = buf; first = buf + cut; }
        if (!*first) continue;
        char *rest = strchr(first, '.');
        // "<>c" style names have no dot; a dot here always starts a nested class name.
        if (rest) *rest++ = 0;
        for (size_t i = 0; i < na; i++) {
            const Il2CppImage *img = p_assembly_get_image(as[i]);
            Il2CppClass *k = img ? p_class_from_name(img, ns, first) : NULL;
            char *seg = rest;
            while (k && seg) {
                char *next = strchr(seg, '.');
                if (next) *next = 0;
                void *it = NULL;
                Il2CppClass *n, *found = NULL;
                while ((n = p_class_get_nested_types(k, &it)) != NULL)
                    if (!strcmp(p_class_get_name(n), seg)) { found = n; break; }
                if (next) *next = '.';
                k = found;
                seg = next ? next + 1 : NULL;
            }
            if (k) return k;
        }
    }
    return NULL;
}

// Code address of the ord-th method called `name` in the class, or NULL.
static const MethodInfo *method_by_name(Il2CppClass *k, const char *name, int ord) {
    void *it = NULL;
    const MethodInfo *mi;
    while ((mi = p_class_get_methods(k, &it)) != NULL) {
        if (strcmp(p_method_get_name(mi), name) != 0) continue;
        if (ord-- == 0) return mi;
    }
    return NULL;
}
static void *method_code(Il2CppClass *k, const char *name, int ord) {
    const MethodInfo *mi = method_by_name(k, name, ord);
    return mi ? *(void *const *)mi : NULL;  // MethodInfo starts with the method pointer
}

static int in_text(const void *p) { return (uint64_t)p >= g_base && (uint64_t)p < g_base + g_text_size; }

// Takes the address of target i from the metadata. Keeps the table address when the lookup fails.
static void resolve_target(int i, void *found, const char *how) {
    struct target *t = &T[i];
    if (found && in_text(found)) {
        uint32_t rva = (uint32_t)((uint64_t)found - g_base);
        if (rva != t->rva) slog("moved    %-70s %#x (table %#x), %s", t->name, rva, t->rva, how);
        t->rva = rva;
    } else slog("NO NAME  %-70s keeps table address %#x (%s: %p)", t->name, t->rva, how, found);
}

// Sets every field offset of fields.h from the game's metadata, by class and field name. Returns the number of
// fields that were not found: their variables keep the offset of Beat Saber 2.04, which may be wrong in another
// game version, so the caller must not patch anything then.
static int resolve_fields(void) {
    int named = 0, moved = 0, missing = 0;
    const char *last = NULL;
    Il2CppClass *k = NULL;
    for (size_t i = 0; i < sizeof(g_fields) / sizeof(g_fields[0]); i++) {
        const struct field *f = &g_fields[i];
        if (!last || strcmp(last, f->cls)) { k = class_by_path(f->cls); last = f->cls; }
        FieldInfo *fi = k ? p_class_get_field_from_name(k, f->name) : NULL;
        if (!fi) { slog("NO FIELD %s: %s.%s (%s), keeps %#x", f->id, f->cls, f->name, k ? "no such field" : "no such class", *f->var); missing++; continue; }
        int32_t off = (int32_t)p_field_get_offset(fi) - (f->flag & FLD_INSIDE ? 0x10 : 0);
        if (off != *f->var) { slog("field moved %s: %s.%s %#x (table %#x)", f->id, f->cls, f->name, off, *f->var); *f->var = off; moved++; }
        named++;
    }
    slog("fields: %d by name, %d of them moved, %d not found", named, moved, missing);
    return missing;
}
static void resolve_targets(void) {
    int named = 0;
    for (int i = 0; i < T_COUNT; i++) {
        const struct target *t = &T[i];
        if (!t->sym) continue;
        char path[256];
        const char *sep = strstr(t->sym, "$$");
        if (!sep || (size_t)(sep - t->sym) >= sizeof(path)) continue;
        memcpy(path, t->sym, sep - t->sym);
        path[sep - t->sym] = 0;
        Il2CppClass *k = class_by_path(path);
        const MethodInfo *mi = k ? method_by_name(k, sep + 2, t->ord) : NULL;
        void *code = mi ? *(void *const *)mi : NULL;
        if (code && in_text(code)) g_tmi[i] = mi;
        resolve_target(i, code, k ? "method by name" : "class not found");
        named++;
    }
    // The two delegate constructors are code shared by many generic classes: taken from the classes of the
    // sprite loader's own delegate fields.
    resolve_target(T_FUNC_CTOR, c_LoadFunc ? method_code(c_LoadFunc, ".ctor", 0) : NULL, "constructor of the field's class");
    resolve_target(T_ACTION_CTOR, c_DestroyFunc ? method_code(c_DestroyFunc, ".ctor", 0) : NULL, "constructor of the field's class");
    // The object walk of the garbage collector's liveness pass is not a managed method: found by its code.
    static const uint8_t live[28] = { 0x48, 0x85, 0xff, 0x0f, 0x84, 0xca, 0x00, 0x00, 0x00, 0x55, 0x48, 0x89, 0xe5, 0x41,
                                      0x57, 0x41, 0x56, 0x41, 0x54, 0x53, 0x48, 0x8b, 0x07, 0x48, 0x89, 0xfb, 0xa8, 0x01 };
    const uint8_t *base = (const uint8_t *)g_base, *hit = NULL;
    int hits = 0;
    if (memcmp(AT(T[T_LIVENESS].rva), live, sizeof(live)) == 0) { hit = AT(T[T_LIVENESS].rva); hits = 1; }
    else
        for (uint64_t o = 0; o + sizeof(live) <= g_text_size; o++)
            if (base[o] == live[0] && !memcmp(base + o, live, sizeof(live))) { hit = base + o; hits++; }
    resolve_target(T_LIVENESS, hits == 1 ? (void *)hit : NULL, "code bytes");
    slog("targets: %d by name, 2 delegate constructors, 1 by code bytes", named);
}

// MethodInfo of the generic method `def` for one type argument (the same object the game's code uses).
static const MethodInfo *inflate1(const MethodInfo *def, Il2CppClass *arg, const char *what) {
    Il2CppClass *typeCls = p_class_from_name(g_corlib, "System", "Type");
    Il2CppObject *ro = def ? p_method_get_object(def, NULL) : NULL;
    if (!typeCls || !ro || !arg) { slog("BAD  inflate %s: type class %p, method object %p, argument %p", what, typeCls, ro, arg); return NULL; }
    Il2CppArray *arr = p_array_new(typeCls, 1);
    *(void **)((char *)arr + 0x20) = p_type_get_object(p_class_get_type(arg));
    const MethodInfo *mk = p_class_get_method_from_name(p_object_get_class(ro), "MakeGenericMethod", 1);
    void *args[1] = { arr };
    Il2CppObject *r = mk ? invoke(what, mk, ro, args) : NULL;
    const MethodInfo *mi = r ? *(const MethodInfo **)((char *)r + 0x10) : NULL;  // Il2CppReflectionMethod.method
    slog("%-4s inflate %s = %p (code %p)", mi ? "ok" : "BAD", what, mi, mi ? *(void *const *)mi : NULL);
    return mi;
}

static int resolve_all(void) {
    int bad = 0;
    size_t na = 0;
    const Il2CppAssembly **as = p_domain_get_assemblies(p_domain_get(), &na);
    for (size_t i = 0; i < na; i++) {
        const Il2CppImage *img = p_assembly_get_image(as[i]);
        const char *nm = img ? p_image_get_name(img) : NULL;
        if (!nm) continue;
        if (!strcmp(nm, "DataModels.dll")) g_img_game = img;
        if (!strcmp(nm, "MediaLoader.dll")) g_img_media = img;
        if (!strcmp(nm, "UnityEngine.CoreModule.dll")) g_img_core = img;
    }
    g_corlib = p_get_corlib();
    slog("assemblies %zu: DataModels.dll %p, MediaLoader.dll %p, UnityEngine.CoreModule.dll %p, corlib %p", na,
         g_img_game, g_img_media, g_img_core, g_corlib);
    if (!g_img_game || !g_img_media || !g_img_core || !g_corlib) {
        for (size_t i = 0; i < na; i++) slog("  assembly %s", p_image_get_name(p_assembly_get_image(as[i])));
        return 0;
    }
    c_String = cls(g_corlib, "System", "String", &bad);
    c_BeatmapLevel = cls(g_img_game, "", "BeatmapLevel", &bad);
    c_BeatmapBasicData = cls(g_img_game, "", "BeatmapBasicData", &bad);
    c_BeatmapLevelPack = cls(g_img_game, "", "BeatmapLevelPack", &bad);
    c_Repo = cls(g_img_game, "", "BeatmapLevelsRepository", &bad);
    c_FsLevelData = cls(g_img_game, "", "FileSystemBeatmapLevelData", &bad);
    c_FileDiff = cls(g_img_game, "", "FileDifficultyBeatmap", &bad);
    c_FsPreview = cls(g_img_game, "", "FileSystemPreviewMediaData", &bad);
    c_SpriteLoader = cls(g_img_media, "", "SpriteAsyncLoader", &bad);
    c_MediaLoader = cls(g_img_media, "", "MediaAsyncLoader", &bad);
    c_CharacteristicSO = cls(g_img_game, "", "BeatmapCharacteristicSO", &bad);
    c_Resources = cls(g_img_core, "UnityEngine", "Resources", &bad);
    if (bad) return 0;
    c_BasicDict = field_class(c_BeatmapLevel, "_beatmapBasicDatas", &bad);
    c_FileDiffDict = field_class(c_FsLevelData, "_difficultyBeatmaps", &bad);
    c_LoadFunc = field_class(c_SpriteLoader, "_loadFunc", &bad);
    c_DestroyFunc = field_class(c_SpriteLoader, "_destroyFunc", &bad);
    if (bad) return 0;
    m_BasicDict_ctor = meth(c_BasicDict, ".ctor", 0, &bad);
    m_BasicDict_Add = meth(c_BasicDict, "Add", 2, &bad);
    m_FileDiffDict_ctor = meth(c_FileDiffDict, ".ctor", 0, &bad);
    m_FileDiffDict_Add = meth(c_FileDiffDict, "Add", 2, &bad);
    m_FindObjectsOfTypeAll = meth(c_Resources, "FindObjectsOfTypeAll", 1, &bad);
    m_LoadSpriteAsync = meth(c_MediaLoader, "LoadSpriteAsync", 2, &bad);
    m_DestroySprite = meth(c_SpriteLoader, "DestroySprite", 1, &bad);
    if (resolve_fields()) bad++;
    return bad == 0;
}

// A system notification, shown only when the plugin cannot work.
static void notify(const char *text) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.useIconImageUri = 1;
    req.targetId = -1;
    snprintf(req.message, sizeof(req.message), "%s", text);
    snprintf(req.iconUri, sizeof(req.iconUri), "%s", "cxml://psnotification/tex_icon_system");
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void *setup_thread(void *arg) {
    OrbisKernelModule h = 0;
    OrbisKernelModuleInfo info;
    int tries = 0;
    slog("setup: waiting for %s", MODULE_NAME);
    while (!find_module(&h, &info)) {
        if (++tries % 600 == 0) slog("still waiting for module (%d s)", tries / 10);
        sceKernelUsleep(100000);
    }
    g_base = (uint64_t)info.segmentInfo[0].address;
    g_text_size = info.segmentInfo[0].size;
    slog("module %s handle=%#x base=%#lx segments=%u", info.name, h, g_base, info.segmentCount);

    int bad = 0;
    for (size_t i = 0; i < N_API; i++) {
        void *a = NULL;
        int r = sceKernelDlsym(h, g_api[i].name, &a);
        *g_api[i].fn = (r == 0) ? a : NULL;
        slog("%-4s %s = %p (rva %#lx)", a ? "ok" : "BAD", g_api[i].name, a, a ? (uint64_t)a - g_base : 0);
        if (!a) bad++;
    }
    if (bad) { slog("ABORT: %d API symbols missing", bad); notify("Custom4Saber: game code not found"); return NULL; }

    // il2cpp_domain_get() lazily creates the domain; wait for the runtime's own static instead (mov rax, [rip+d32]).
    const uint8_t *dg = (const uint8_t *)p_domain_get;
    if (!(dg[0] == 0x48 && dg[1] == 0x8B && dg[2] == 0x05)) {
        char hb[3 * 12 + 1];
        hexbytes(hb, dg, 12);
        slog("ABORT: unexpected il2cpp_domain_get code: %s", hb);
        return NULL;
    }
    int32_t disp;
    memcpy(&disp, dg + 3, 4);
    void *volatile *s_domain = (void *volatile *)(dg + 7 + disp);
    tries = 0;
    while (*s_domain == NULL) {
        if (++tries % 600 == 0) slog("still waiting for IL2CPP domain (%d s)", tries / 10);
        sceKernelUsleep(100000);
    }
    slog("domain static set after %d polls; waiting 3 s for il2cpp_init", tries);
    sceKernelUsleep(3000000);
    Il2CppDomain *dom = p_domain_get();
    Il2CppThread *th = dom ? p_thread_attach(dom) : NULL;
    slog("domain %p, thread %p", dom, th);
    if (!th) return NULL;

    if (!resolve_all()) {
        slog("ABORT: resolution failed, nothing patched");
        notify("Custom4Saber: game code not found");
    } else {
        resolve_targets();
        // Task.FromResult<T> for the three result types in use: MethodInfo from the metadata, code address from it.
        Il2CppClass *task = p_class_from_name(g_corlib, "System.Threading.Tasks", "Task");
        const MethodInfo *fr = task ? p_class_get_method_from_name(task, "FromResult", 1) : NULL;
        g_mi_repo = (void *)inflate1(fr, c_Repo, "Task.FromResult<BeatmapLevelsRepository>");
        g_mi_bool = (void *)inflate1(fr, p_class_from_name(g_corlib, "System", "Boolean"), "Task.FromResult<bool>");
        g_mi_obj = (void *)inflate1(fr, p_class_from_name(g_corlib, "System", "Object"), "Task.FromResult<object>");
        resolve_target(T_FROMRESULT_BOOL, g_mi_bool ? *(void **)g_mi_bool : NULL, "generic method");
        resolve_target(T_FROMRESULT_OBJ, g_mi_obj ? *(void **)g_mi_obj : NULL, "generic method");
        int ok = g_mi_repo && g_mi_bool && g_mi_obj;
        for (int i = 0; i < T_COUNT; i++) ok &= check_target(i);
        if (!ok) {
            slog("ABORT: a method of the game does not fit (see SIGNATURE and MISMATCH above), nothing patched");
            notify("Custom4Saber: this game version does not fit (tested: 2.04)");
            p_thread_detach(th);
            return NULL;
        }
        int n = 0;
        n += detour(T_FROMRESULT_OBJ, (void *)hk_FromResultObj, (void **)&o_FromResultObj);
        n += detour(T_LOAD_FROM_AB, (void *)hk_LoadFromAB, (void **)&o_LoadFromAB);
        n += detour(T_CHECK_FROM_AB, (void *)hk_CheckFromAB, (void **)&o_CheckFromAB);
        n += detour(T_ENTITLEMENT, (void *)hk_Entitlement, (void **)&o_Entitlement);
        n += detour(T_MODEL_LOAD, (void *)hk_ModelLoad, (void **)&o_ModelLoad);
        n += detour(T_MODEL_CHECK, (void *)hk_ModelCheck, (void **)&o_ModelCheck);
        if (n == 6) n += patch_enable_custom();
        slog("%s: %d/7 patches", n == 7 ? "READY" : "PARTIAL", n);
        slog("menu frame hook: %d", detour(T_EVENTSYSTEM_UPDATE, (void *)hk_EsUpdate, (void **)&o_EsUpdate));
        slog("song frame hook: %d", detour(T_ATSC_UPDATE, (void *)hk_AtscUpdate, (void **)&o_AtscUpdate));
        install_mapping_extensions();
        install_custom_data();
        install_crash_handler();
        if (n != 7) notify("Custom4Saber: could not start");
    }
    p_thread_detach(th);
    slog("setup done");
    g_setup_thread = (uintptr_t)scePthreadSelf();
    for (unsigned tick = 0; ; tick++) {
        sceKernelUsleep(1000000);
        if (g_crashed == 1 && (tick & 1)) {  // a thread faulted and is parked: start the game again, keep trying
            static int tries;
            int r = sceSystemServiceLoadExec("/app0/eboot.bin", NULL);
            if (tries++ < 8) slog("CRASH: sceSystemServiceLoadExec try %d returned %#x", tries, r);
        }
    }
    return NULL;
}

// ---------------------------------------------------------------- plugin entry

int32_t attr_public plugin_load(int32_t argc, const char *argv[]) {
    if (scePthreadMutexInit(&g_logmtx, NULL, "c4s_log") == 0) g_logmtx_ok = 1;
    if (file_exists(LOG_FLAG)) g_logfd = sceKernelOpen(LOG_PATH, K_O_WRONLY | K_O_CREAT | K_O_APPEND, 0666);
    if (g_logfd >= 0 && sceKernelLseek(g_logfd, 0, 2) > 8 * 1024 * 1024) {  // a log that grew large starts again
        sceKernelClose(g_logfd);
        g_logfd = sceKernelOpen(LOG_PATH, K_O_WRONLY | K_O_CREAT | K_O_APPEND | 0x0400, 0666);
    }
    slog("==== custom4saber %08x plugin_load (log fd %d) ====", g_pluginVersion, g_logfd);
    // plugin_load stays minimal (on v1.00 a GoldHEN SDK syscall here hung the game).
    OrbisPthreadAttr attr;
    OrbisPthread th;
    scePthreadAttrInit(&attr);
    scePthreadAttrSetstacksize(&attr, 512 * 1024);
    int r = scePthreadCreate(&th, &attr, setup_thread, NULL, "c4s_setup");
    slog("setup thread %#x", r);
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char *argv[]) {
    slog("plugin_unload");
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void *args) { return 0; }

int32_t attr_module_hidden module_stop(int64_t argc, const void *args) { return 0; }
