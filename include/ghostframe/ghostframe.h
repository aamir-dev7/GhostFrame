#ifndef GHOSTFRAME_H
#define GHOSTFRAME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(CE_BUILDING_LIBRARY) && defined(CE_STATIC_LIBRARY)
#error CE_BUILDING_LIBRARY and CE_STATIC_LIBRARY are mutually exclusive
#elif defined(CE_STATIC_LIBRARY)
#define CE_API
#elif defined(CE_BUILDING_LIBRARY)
#define CE_API __declspec(dllexport)
#else
#define CE_API __declspec(dllimport)
#endif

#define CE_API_VERSION_MAJOR 2u
#define CE_API_VERSION_MINOR 1u
#define CE_API_VERSION ((CE_API_VERSION_MAJOR << 16) | CE_API_VERSION_MINOR)

typedef int32_t ce_status_t;
#define CE_OK 0
#define CE_E_INVALID_ARGUMENT (-1)
#define CE_E_INVALID_STATE (-2)
#define CE_E_BUSY (-3)
#define CE_E_VERSION (-4)
#define CE_E_PACKAGE (-5)
#define CE_E_UNSUPPORTED (-6)
#define CE_E_TIMEOUT (-7)
#define CE_E_SETTINGS (-8)
#define CE_E_CONFLICT (-9)
#define CE_E_IPC (-10)
#define CE_E_PROCESS (-11)
#define CE_E_IO (-12)
#define CE_E_NO_MEMORY (-13)
#define CE_E_BUFFER_TOO_SMALL (-14)
#define CE_E_NOT_FOUND (-15)
#define CE_E_CANCELED (-16) 
#define CE_E_INTERNAL (-100)

typedef struct ce_runtime ce_runtime_t;
typedef uint64_t ce_request_t; 

#pragma pack(push, 8)

CE_API uint32_t ce_api_version(void);
CE_API const char* ce_version_string(void);              
CE_API const char* ce_status_string(ce_status_t status); 

#define CE_FEATURE_GLOBAL_HOTKEYS (1u << 0)  
#define CE_FEATURE_DESKTOP_OVERLAY (1u << 1) 
#define CE_FEATURE_CRASH_HANDLER (1u << 2)   
#define CE_FEATURE_WATCH_SETTINGS (1u << 3)  
#define CE_FEATURE_ISOLATED_HELPERS (1u << 4) 
#define CE_FEATURE_PROCESS_TUNING (1u << 5)   
#define CE_FEATURE_SELF_ROLE_HOST (1u << 6)   

typedef struct ce_runtime_desc {
    uint32_t struct_size;    
    uint32_t api_version;    
    const char* package_dir; 
    const char* data_dir;    
    const char* client_name; 
    uint32_t features;       
    uint32_t reserved;       
    const char* settings_path;
} ce_runtime_desc_t;

CE_API ce_status_t ce_runtime_desc_init(ce_runtime_desc_t* desc, uint32_t struct_size, uint32_t api_version);
CE_API ce_status_t ce_runtime_create(const ce_runtime_desc_t* desc, ce_runtime_t** out_runtime);
CE_API ce_status_t ce_runtime_request_shutdown(ce_runtime_t* runtime);
CE_API ce_status_t ce_runtime_shutdown(ce_runtime_t* runtime, uint32_t timeout_ms);
CE_API ce_status_t ce_runtime_destroy(ce_runtime_t* runtime);

#define CE_RUNTIME_STARTING 1
#define CE_RUNTIME_READY 2
#define CE_RUNTIME_STOPPING 3
#define CE_RUNTIME_STOPPED 4
#define CE_RUNTIME_FAILED 5

#define CE_RECORDING_IDLE 0
#define CE_RECORDING_STARTING 1 
#define CE_RECORDING_LIVE 2
#define CE_RECORDING_STOPPING 3 

#define CE_MODE_VIDEO 1
#define CE_MODE_AUDIO_ONLY 2

#define CE_HELPER_INJECT (1u << 0)
#define CE_HELPER_MEDIA (1u << 1)
#define CE_HELPER_LOGGER (1u << 2)
#define CE_HELPER_SENSORS (1u << 3)

typedef struct ce_status_info {
    uint32_t struct_size;
    int32_t runtime_state;     
    int32_t recording_state;   
    int32_t recording_mode;    
    uint64_t recording_id;     
    uint32_t helpers_ready;    
    uint32_t finalizing_count; 
    uint64_t settings_revision;
} ce_status_info_t;

CE_API ce_status_t ce_runtime_get_status(const ce_runtime_t* runtime, ce_status_info_t* out);

#define CE_READINESS_INITIALIZING 1
#define CE_READINESS_READY        2
#define CE_READINESS_ERROR        3
#define CE_READINESS_RECORDING    4
#define CE_READINESS_PAUSED       5

typedef struct ce_readiness_info {
    uint32_t struct_size;
    int32_t state;
    uint32_t encoder_ready;
    uint32_t capture_ready;
    char encoder_name[48];
    char detail[160];
    char capture_mode[16];
    char target_exe[128];
    uint32_t target_pid;
} ce_readiness_info_t;

CE_API ce_status_t ce_runtime_get_readiness(const ce_runtime_t* runtime, ce_readiness_info_t* out);
CE_API ce_status_t ce_runtime_set_hotkey_capture_active(ce_runtime_t* runtime, uint32_t active);
CE_API ce_status_t ce_runtime_set_capture_mode(ce_runtime_t* runtime, const char* mode, ce_request_t* out);

CE_API ce_status_t ce_recording_start(ce_runtime_t* rt, int32_t mode, const char* reason, ce_request_t* out);
CE_API ce_status_t ce_recording_stop(ce_runtime_t* rt, const char* reason, ce_request_t* out);
CE_API ce_status_t ce_recording_toggle(ce_runtime_t* rt, int32_t mode, const char* reason, ce_request_t* out);
CE_API ce_status_t ce_overlay_toggle(ce_runtime_t* rt, ce_request_t* out);
CE_API ce_status_t ce_benchmark_toggle(ce_runtime_t* rt, ce_request_t* out);
CE_API ce_status_t ce_screenshot_take(ce_runtime_t* rt, ce_request_t* out);
CE_API ce_status_t ce_screenshot_take_region(ce_runtime_t* rt, int32_t x, int32_t y, int32_t width, int32_t height,
                                             ce_request_t* out);
CE_API ce_status_t ce_target_launch(ce_runtime_t* rt, const char* command_line, ce_request_t* out);

#define CE_EVENT_RUNTIME_STATE 1
#define CE_EVENT_COMMAND_COMPLETED 2
#define CE_EVENT_RECORDING_STATE 3
#define CE_EVENT_RECORDING_FINALIZED 4 
#define CE_EVENT_SCREENSHOT 5
#define CE_EVENT_SETTINGS_CHANGED 6
#define CE_EVENT_SETTINGS_REJECTED 7 
#define CE_EVENT_HELPER 8
#define CE_EVENT_HOTKEY 9 
#define CE_EVENT_EVENTS_DROPPED 10
#define CE_EVENT_RECORDING_RECOVERED 11 

#define CE_HELPER_STATE_READY 1
#define CE_HELPER_STATE_LOST 2
#define CE_HELPER_STATE_RECOVERED 3

#define CE_SETTINGS_SOURCE_API 1
#define CE_SETTINGS_SOURCE_FILE 2

#define CE_HOTKEY_RECORD 1
#define CE_HOTKEY_AUDIO_ONLY 2
#define CE_HOTKEY_SCREENSHOT 3
#define CE_HOTKEY_OVERLAY 4
#define CE_HOTKEY_BENCHMARK 5
#define CE_HOTKEY_SIDE_OVERLAY 6
#define CE_HOTKEY_SAVE_REPLAY 7
#define CE_HOTKEY_PAUSE_RESUME 8
#define CE_HOTKEY_REGION_SHOT 9

typedef struct ce_event {
    uint32_t struct_size; 
    int32_t type;         
    uint64_t sequence;    
    int64_t time_us;      
    ce_request_t request; 
    ce_status_t status;   
    uint32_t reserved0;
    const char* message; 
    union {
        struct {
            int32_t state;
        } runtime;
        struct {
            uint64_t recording_id;
            int32_t state;
            int32_t mode;
            uint32_t failure;
        } recording;
        struct {
            uint64_t recording_id;
            const char* output_path;
        } finalized;
        struct {
            const char* const* paths;
            uint32_t path_count;
        } screenshot;
        struct {
            uint64_t revision;
            int32_t source;
        } settings;
        struct {
            uint32_t helper;
            int32_t state;
        } helper;
        struct {
            int32_t action;
        } hotkey;
        struct {
            uint64_t count;
        } dropped;
        uint8_t reserved[64];
    } data;
} ce_event_t;

CE_API ce_status_t ce_runtime_next_event(ce_runtime_t* rt, uint32_t timeout_ms, const ce_event_t** out);
CE_API ce_status_t ce_runtime_release_event(ce_runtime_t* rt, const ce_event_t* event);
CE_API void* ce_runtime_event_handle(ce_runtime_t* rt);

#define CE_LOG_ERROR 1
#define CE_LOG_WARN 2
#define CE_LOG_INFO 3
#define CE_LOG_DEBUG 4
CE_API ce_status_t ce_runtime_log(ce_runtime_t* rt, int32_t level, const char* message);

typedef struct ce_settings_edit ce_settings_edit_t;

#define CE_DIAG_WARNING 1
#define CE_DIAG_ERROR 2

typedef struct ce_settings_diagnostic {
    uint32_t struct_size; 
    int32_t severity;     
    const char* section;  
    const char* key;      
    const char* message;  
} ce_settings_diagnostic_t;

CE_API ce_status_t ce_settings_get(ce_runtime_t* rt, const char* section, const char* key, char* buf, size_t capacity,
                                   size_t* needed);
CE_API ce_status_t ce_settings_begin(ce_runtime_t* rt, ce_settings_edit_t** out_edit);
CE_API ce_status_t ce_settings_set(ce_settings_edit_t* edit, const char* section, const char* key, const char* value);
CE_API ce_status_t ce_settings_commit(ce_settings_edit_t* edit, ce_request_t* out);
CE_API ce_status_t ce_settings_diagnostic_count(const ce_settings_edit_t* edit, uint32_t* count);
CE_API ce_status_t ce_settings_get_diagnostic(const ce_settings_edit_t* edit, uint32_t index,
                                              ce_settings_diagnostic_t* out);
CE_API void ce_settings_discard(ce_settings_edit_t* edit);
#define CE_SETUP_SENSOR_DRIVER_INSTALL     1
#define CE_SETUP_SENSOR_DRIVER_UNINSTALL   2
#define CE_SETUP_ELEVATION_SERVICE_INSTALL 3
#define CE_SETUP_ELEVATION_SERVICE_REMOVE  4
#define CE_SETUP_CLIENT_AUTOSTART_ON       5
#define CE_SETUP_CLIENT_AUTOSTART_OFF      6
#define CE_SETUP_LAUNCH_ELEVATED_ON        7
#define CE_SETUP_LAUNCH_ELEVATED_OFF       8
#define CE_SETUP_SENSOR_OFFER_DISMISS      9
#define CE_SETUP_CLIENT_AUTOSTART_REPAIR   10

typedef struct ce_setup_status {
    uint32_t struct_size;
    uint32_t sensor_driver_installed;     
    int32_t  elevation_service_state;     
    uint32_t client_autostart;            
    uint32_t sensor_driver_offer;         
    uint32_t launch_elevated;             
    uint32_t elevation_service_preferred; 
} ce_setup_status_t;

CE_API ce_status_t ce_setup_request(ce_runtime_t* rt, int32_t action, ce_request_t* out);
CE_API ce_status_t ce_setup_get_status(ce_runtime_t* rt, ce_setup_status_t* out);

typedef struct ce_monitor_info {
    char    id[256];   
    char    name[128]; 
    int32_t left, top, right, bottom;
    uint32_t primary; 
} ce_monitor_info_t;

CE_API ce_status_t ce_enumerate_monitors(ce_monitor_info_t* items, uint32_t item_size, uint32_t capacity,
                                         uint32_t* count);

#define CE_GAME_FLAG_DETECTED       (1u << 0)
#define CE_GAME_FLAG_MANUAL         (1u << 1)
#define CE_GAME_FLAG_PROFILE        (1u << 2)
#define CE_GAME_FLAG_HOOKED         (1u << 3)
#define CE_GAME_FLAG_ACTIVE_CAPTURE (1u << 4)
#define CE_GAME_FLAG_FULLSCREEN     (1u << 5)
#define CE_GAME_FLAG_SELECTED       (1u << 6)
#define CE_GAME_FLAG_WINDOW         (1u << 7)
#define CE_GAME_FLAG_FOREGROUND     (1u << 8)

typedef struct ce_game_info {
    uint32_t struct_size;
    uint32_t pid;
    uint32_t flags;
    char exe_name[128];
    char display_name[128];
    char graphics_api[32];
    char capture_mode[32];
} ce_game_info_t;

CE_API ce_status_t ce_games_query(ce_runtime_t* runtime, ce_game_info_t* items, uint32_t item_size,
                                  uint32_t capacity, uint32_t* count);
CE_API ce_status_t ce_games_add_manual(ce_runtime_t* runtime, const char* exe_name_or_path, ce_request_t* out);
CE_API ce_status_t ce_games_remove_manual(ce_runtime_t* runtime, const char* exe_name, ce_request_t* out);
CE_API ce_status_t ce_games_select_target(ce_runtime_t* runtime, const char* exe_name, uint32_t pid, ce_request_t* out);
CE_API ce_status_t ce_processes_query(ce_runtime_t* runtime, ce_game_info_t* items, uint32_t item_size,
                                      uint32_t capacity, uint32_t* count);

CE_API int32_t ce_role_host_main(void);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif 
