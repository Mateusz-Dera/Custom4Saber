// Hook targets of the custom data layer (Chroma colours, Noodle Extensions draft). Included by main.c.
#define NX_TARGET_IDS \
    T_NX_V3_JSON, T_NX_V2_JSON, T_NX_V3_SAVE, T_NX_V2_SAVE, T_NX_NOTE_CUT, T_NX_NOTE_MISSED, T_NX_NOTE_STARTJUMP, \
    T_NX_NOTE_INIT, T_NX_MV_INIT, T_NX_OBST_INIT, T_CH_NOTE_VIS, T_CH_SPAWN_FX, T_CH_LIGHT, T_CH_EV_COPY, T_PF_OBST_UPDATE, T_PF_SPARKLE, T_PF_HEAD, T_PF_HAPTIC, T_AN_NOTE_UPDATE, T_CH_RING, T_CH_LASER, T_SL_SPAWN, T_SL_BURST, T_SL_COPY, T_SL_INIT, T_SL_UPDATE, T_BOX_REFRESH, T_GC_INSTALL, T_NX_OBST_LEN, T_NX_PLAYER_XF
#define NX_TARGET_ROWS \
    [T_NX_V3_JSON] = { "BeatmapDataLoaderVersion3.BeatmapDataLoader.GetBeatmapDataFromSaveDataJson", 0x9E7E90, \
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16 }, \
    [T_NX_V2_JSON] = { "BeatmapDataLoaderVersion2_6_0AndEarlier.BeatmapDataLoader.GetBeatmapDataFromSaveDataJson", 0x9EDFE0, \
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16 }, \
    [T_NX_V3_SAVE] = { "BeatmapDataLoaderVersion3.BeatmapDataLoader.GetBeatmapDataFromSaveData", 0x9E7F90, \
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\xb8\x00\x00\x00", 20 }, \
    [T_NX_V2_SAVE] = { "BeatmapDataLoaderVersion2_6_0AndEarlier.BeatmapDataLoader.GetBeatmapDataFromSaveData", 0x9EE0E0, \
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\x88\x00\x00\x00", 20 }, \
    [T_NX_NOTE_CUT] = { "BeatmapObjectManager.HandleNoteControllerNoteWasCut", 0x1B5A140, \
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x50\x48\x8b\x47\x30\x48\x89\xf3", 17 }, \
    [T_NX_NOTE_MISSED] = { "NoteController.SendNoteWasMissedEvent", 0x1B63A50, \
                           "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16 }, \
    [T_NX_NOTE_STARTJUMP] = { "NoteController.HandleNoteDidStartJump", 0x1B6AB50, \
                              "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x50\x80\x3d", 16 }, \
    [T_NX_NOTE_INIT] = { "NoteController.Init", 0x1B62950, \
                         "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x48\x48\x8b\x05", 20 }, \
    [T_NX_OBST_INIT] = { "ObstacleController.Init", 0x1B75D30, \
                         "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\x98\x00\x00\x00", 20 }, \
    [T_CH_NOTE_VIS] = { "ColorNoteVisuals.HandleNoteControllerDidInit", 0x1B66DE0, \
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x28\x48\x8b\x05", 20 }, \
    [T_CH_SPAWN_FX] = { "BeatEffectSpawner.HandleNoteDidStartJump", 0x1C738D0, \
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\x98\x00\x00\x00", 20 }, \
    [T_CH_LIGHT] = { "LightSwitchEventEffect.HandleColorChangeBeatmapEvent", 0x1C8C170, \
                     "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x48\x83\xe4\xe0\x48\x81\xec\xc0\x00\x00\x00", 20 }, \
    [T_CH_EV_COPY] = { "BasicBeatmapEventData.GetCopy", 0x351980, "\x55\x48\x89\xe5\x53\x48\x83\xec\x18\x80\x3d", 11 }, \
    [T_NX_OBST_LEN] = { "ObstacleController.GetObstacleLength", 0x1B76730, "\x55\x48\x89\xe5\x41\x56\x53\x48\x83\xec\x30\x80\x3d", 13 }, \
    [T_NX_PLAYER_XF] = { "PlayerTransforms.Update", 0x1D108D0, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x30", 15 }, \
    [T_PF_OBST_UPDATE] = { "ObstacleController.ManualUpdate", 0x1B57D10, \
                           "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x40", 15 }, \
    [T_PF_SPARKLE] = { "ObstacleSaberSparkleEffectManager.Update", 0x1C79410, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\x88", 17 }, \
    [T_PF_HEAD] = { "PlayerHeadAndObstacleInteraction.Update", 0x1D0F7B0, "\x55\x48\x89\xe5\x41\x56\x53\x80\x3d", 9 }, \
    [T_PF_HAPTIC] = { "ArcAndObstacleHapticEffectManager.Update", 0x1C616B0, "\x55\x48\x89\xe5\x53\x50\x48\x8b\x47\x48\x48\x89\xfb\x80\x78\x21\x00", 17 }, \
    [T_AN_NOTE_UPDATE] = { "NoteController.Update", 0x1B6A820, \
                           "\x48\x8b\x07\x48\x8b\x88\x38\x02\x00\x00\x48\x8b\xb0\x40\x02\x00\x00", 17 }, \
    [T_CH_RING] = { "TrackLaneRingsRotationEffectSpawner.HandleBeatmapEvent", 0x1CA0120, \
                    "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x48\x83\xec\x18\x8b\x47\x34", 16 }, \
    [T_CH_LASER] = { "LightRotationEventEffect.HandleBeatmapEvent", 0x1C8B970, \
                     "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x30", 15 }, \
    [T_NX_MV_INIT] = { "VariableMovementDataProvider.Init", 0x1B60800, \
                       "\x55\x48\x89\xe5\x53\x50\xc4\x41\x38\x57\xc0\xc5\x78\x2e\xc4", 15 }, \
    [T_SL_SPAWN] = { "BeatmapObjectSpawnMovementData.GetSliderSpawnData", 0x1B5C1B0, \
                     "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x68", 17 }, \
    [T_SL_BURST] = { "BurstSliderSpawner.ProcessSliderData", 0x1B5C6E0, \
                     "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\xd8\x00\x00\x00", 20 }, \
    [T_SL_COPY] = { "SliderData.GetCopy", 0x355C40, \
                    "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x48", 17 }, \
    [T_SL_INIT] = { "SliderController.Init", 0x1C52CC0, \
                    "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x68", 17 }, \
    [T_SL_UPDATE] = { "SliderController.ManualUpdate", 0x1C55CC0, \
                      "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xec\x18", 17 }, \
    [T_BOX_REFRESH] = { "ParametricBoxController.Refresh", 0x1998CD0, \
                        "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xec\x60", 15 }, \
    [T_GC_INSTALL] = { "GameplayCoreInstaller.InstallBindings", 0x1D252E0, \
                       "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xec\x88\x00\x00\x00", 20 },
