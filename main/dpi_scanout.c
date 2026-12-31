#include "dpi_scanout.h"

#include "bsp/esp-bsp.h"
#include "esp_system.h"
#include "hal/axi_icm_ll.h"
#include "hal/mipi_dsi_brg_ll.h"
#include "soc/mipi_dsi_bridge_struct.h"

void __real_esp_restart(void);

static int s_panel_up;
static int s_boot_hold;
static int s_ota_hold;

static void backlight_apply(void)
{
    if (!s_panel_up) {
        return;
    }
    if (s_boot_hold || s_ota_hold) {
        (void)bsp_display_brightness_set(0);
    }
}

void dpi_scanout_prefer(void)
{
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, 15);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, 15);
    MIPI_DSI_BRIDGE.dpi_rsv_dpi_data.dpi_rsv_data = 0;
    mipi_dsi_brg_ll_update_dpi_config(&MIPI_DSI_BRIDGE);
    s_panel_up = 1;
}

void dpi_backlight_boot_hold(void)
{
    s_boot_hold = 1;
    backlight_apply();
}

void dpi_backlight_boot_release(void)
{
    s_boot_hold = 0;
}

void dpi_backlight_ota_hold(void)
{
    s_ota_hold = 1;
    backlight_apply();
}

void dpi_backlight_ota_release(void)
{
    s_ota_hold = 0;
}

int dpi_backlight_held(void)
{
    return s_boot_hold || s_ota_hold;
}

void __wrap_esp_restart(void)
{
    if (s_panel_up) {
        (void)bsp_display_brightness_set(0);
    }
    __real_esp_restart();
}
