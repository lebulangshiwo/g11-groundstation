"""Install the reviewable LVGL overlay into our separate official SDK checkout."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import subprocess

BASELINE = "b3917ed3c3a0eef0afc6548ba6a00cffc61d2293"

def replace_once(path, old, new):
    content = path.read_text(encoding="utf-8")
    if new in content:
        return
    if content.count(old) != 1:
        raise RuntimeError(f"Upstream context changed; review before editing: {path}")
    path.write_text(content.replace(old, new, 1), encoding="utf-8", newline="\n")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path, required=True)
    args = parser.parse_args()
    sdk = args.sdk.resolve()
    controller = Path(__file__).resolve().parents[1]
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=sdk, text=True).strip()
    if head != BASELINE:
        raise RuntimeError("SDK revision differs from the reviewed baseline")
    native = controller / "lvgl/src"
    assert (native / "gcs_font_32.c").is_file(), "Generate the subset font first"
    replace_once(sdk / "app/Makefile", "# 主程序源文件", "# GCS overlay: opt-in native inspection UI; original UI remains selectable.\nGCS_NATIVE_UI ?= 0\nCFLAGS += -DGCS_NATIVE_UI=$(GCS_NATIVE_UI)\n\n# 主程序源文件")
    replace_once(sdk / "app/Makefile", "LDFLAGS ?= -lm -lpthread", "LDFLAGS ?= -lm -lpthread\nLDFLAGS += -ldl # Optional native NetBridge state adapter")
    replace_once(sdk / "app/yunzhuo/lvgl_ui/main_pages/ui_video.c",
        "void ui_video_init(UIManager* guider_ui) {",
        '#include "g11_platform.h"\n\nvoid ui_video_init(UIManager* guider_ui) {\n#if GCS_NATIVE_UI\n    guider_ui->video_screen = gcs_g11_screen_create();\n    return;\n#endif')
    replace_once(sdk / "app/yunzhuo/yunzhuo_main.c",
        "    osd_protocol_init(OSD_PROTOCOL_MAVLINK);",
        "#if !GCS_NATIVE_UI\n    osd_protocol_init(OSD_PROTOCOL_MAVLINK);\n#endif /* Team protocol is supplied by its own native adapter. */")
    replace_once(sdk / "app/yunzhuo/yunzhuo_main.c",
        "static void video_start_timer_cb(lv_timer_t *timer)\n{\n    config_video_ctrl_start();\n    lv_timer_del(timer);  \n}",
        "#if GCS_NATIVE_UI\nstatic void gcs_video_start_execute(void *data, int *result)\n{\n    (void)data;\n    *result = config_video_ctrl_start();\n}\n#endif\n\nstatic void video_start_timer_cb(lv_timer_t *timer)\n{\n#if GCS_NATIVE_UI\n    if (!async_worker_post(TASK_RTSP_SWITCH, gcs_video_start_execute, NULL, NULL))\n        fprintf(stderr, \"GCS: video start queue unavailable\\n\");\n#else\n    config_video_ctrl_start();\n#endif\n    lv_timer_del(timer);\n}")
    evdev = sdk / "app/lv_drivers/indev/evdev.c"
    replace_once(evdev, '#include "evdev.h"\n',
        '#include "evdev.h"\n#if GCS_NATIVE_UI\n#include "g11_platform.h"\n#endif\n')
    replace_once(evdev, '    while(read(evdev_fd, &in, sizeof(struct input_event)) > 0) {\n',
        '    while(read(evdev_fd, &in, sizeof(struct input_event)) > 0) {\n#if GCS_NATIVE_UI\n'
        '        gcs_g11_touch_event(&in);\n#endif\n')
    replace_once(evdev, '    data->state = evdev_button;\n\n    if(data->point.x < 0)',
        '    data->state = evdev_button;\n#if GCS_NATIVE_UI\n'
        '    gcs_g11_touch_filter(data);\n#endif\n\n    if(data->point.x < 0)')
    destination = sdk / "app/yunzhuo/lvgl_ui/gcs_native"
    startup = sdk / "app/yunzhuo/yunzhuo_main.c"
    start_screen = "    lv_scr_load(g_ui_manager.start_screen);"
    previous_startup = (
        '#if GCS_NATIVE_UI\n    if (getenv("GCS_CLOUD_BENCHMARK")) ui_show_video_screen();'
        '\n    else\n#endif\n    ' + start_screen
    )
    previous_autostart = """#if GCS_NATIVE_UI
    if (getenv("GCS_CLOUD_BENCHMARK")) {
        ui_show_video_screen();
    } else if (getenv("GCS_AUTOSTART")) {
        if (!g_ui_manager.video_screen) exit(EXIT_FAILURE);
        ui_show_video_screen();
        lv_timer_create(video_start_timer_cb, 50, NULL);
        lv_timer_t *ready = lv_timer_create(gcs_boot_ready_cb, 700, NULL);
        if (!ready) exit(EXIT_FAILURE);
        lv_timer_set_repeat_count(ready, 1);
    } else
#endif
        lv_scr_load(g_ui_manager.start_screen);"""
    native_startup = """#if GCS_NATIVE_UI
    if (getenv("GCS_CLOUD_BENCHMARK")) {
        ui_show_video_screen();
    } else
#endif
        lv_scr_load(g_ui_manager.start_screen);
#if GCS_NATIVE_UI
    if (getenv("GCS_BOOT_READY_FILE")) {
        if (!g_ui_manager.video_screen) exit(EXIT_FAILURE);
        lv_timer_t *ready = lv_timer_create(gcs_boot_ready_cb, 700, NULL);
        if (!ready) exit(EXIT_FAILURE);
        lv_timer_set_repeat_count(ready, 1);
    }
#endif"""
    content = startup.read_text(encoding="utf-8")
    old_startup = next((old for old in (previous_autostart, previous_startup) if old in content), start_screen)
    replace_once(startup, old_startup, native_startup)
    ready_callback = """#if GCS_NATIVE_UI
static void gcs_boot_ready_cb(lv_timer_t *timer)
{
    (void)timer;
    const char *path = getenv("GCS_BOOT_READY_FILE");
    lv_obj_t *active = lv_scr_act();
    if (!path || (active != g_ui_manager.start_screen && active != g_ui_manager.video_screen)) return;
    FILE *ready = fopen(path, "w");
    if (ready) fclose(ready);
}
#endif

static void event_cb(lv_event_t * e)"""
    previous_ready = ready_callback.replace(
        "    lv_obj_t *active = lv_scr_act();\n"
        "    if (!path || (active != g_ui_manager.start_screen && active != g_ui_manager.video_screen)) return;",
        "    if (!path || lv_scr_act() != g_ui_manager.video_screen) return;",
    )
    old_ready = previous_ready if previous_ready in content else "static void event_cb(lv_event_t * e)"
    replace_once(startup, old_ready, ready_callback)
    destination.mkdir(parents=True, exist_ok=True)
    for source in native.iterdir():
        if source.is_file():
            shutil.copy2(source, destination / source.name)
    record = {"upstream": "https://gitee.com/quanzhou-yunzhuo/g11.git", "baseline": head,
        "native_sources": {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in native.iterdir() if p.is_file()},
        "activation": "make -C app GCS_NATIVE_UI=1", "hardware_deployed": False}
    (sdk / "gcs-overlay.json").write_text(json.dumps(record, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"sdk": str(sdk), "baseline": head, "source_files_installed": len(record["native_sources"])}, ensure_ascii=False))

if __name__ == "__main__":
    main()
