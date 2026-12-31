#include "dpi_scanout.h"

#include "hal/axi_icm_ll.h"

void dpi_scanout_prefer(void)
{
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, 15);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, 15);
}
