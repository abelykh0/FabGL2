// FabGL Emulator - ESP32 peripheral registers.
// I2S0/I2S1 are plain structures read by the emulated peripherals (i2s.cpp): the video "monitor" (I2S1, LCD mode)
// and the DAC (I2S0). Address fields are uintptr_t: on the host the DMA descriptors live in 64 bit memory.
#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif


///////////////////////////////////////////////////////////////////////////////////////////////////
// clocks, interrupt sources, signals

#define APB_CLK_FREQ          80000000
#define REF_CLK_FREQ          1000000
#define XTAL_CLK_FREQ         40000000
#define CPU_CLK_FREQ          240000000
#define RTC_XTAL_FREQ_40M     40

#define ETS_WIFI_MAC_INTR_SOURCE   0
#define ETS_GPIO_INTR_SOURCE       22
#define ETS_I2S0_INTR_SOURCE       32
#define ETS_I2S1_INTR_SOURCE       33
#define ETS_UART0_INTR_SOURCE      34
#define ETS_UART1_INTR_SOURCE      35
#define ETS_UART2_INTR_SOURCE      36
#define ETS_RTC_CORE_INTR_SOURCE   46

#define I2S0O_DATA_OUT0_IDX        140
#define I2S1O_DATA_OUT0_IDX        166
#define I2S0O_BCK_OUT_IDX          12
#define I2S1O_BCK_OUT_IDX          13
#define SIG_GPIO_OUT_IDX           256
#define U0TXD_OUT_IDX              14
#define U0RXD_IN_IDX               14
#define U1TXD_OUT_IDX              17
#define U1RXD_IN_IDX               17
#define U2TXD_OUT_IDX              198
#define U2RXD_IN_IDX               198

// pin mux (no effect)
#define PIN_CTRL                       0
#define GPIO_PIN_REG_0                 0
#define FUNC_GPIO0_CLK_OUT1            1
#define FUNC_GPIO0_GPIO0               2
#define PIN_FUNC_GPIO                  2
#define PIN_FUNC_SELECT(reg, func)     do { (void)(reg); (void)(func); } while (0)
#define PIN_INPUT_ENABLE(reg)          do { (void)(reg); } while (0)
#define PIN_PULLUP_EN(reg)             do { (void)(reg); } while (0)
#define PIN_PULLUP_DIS(reg)            do { (void)(reg); } while (0)
#define GPIO_PIN_MUX_REG               emu_gpio_pin_mux_reg
extern uint32_t emu_gpio_pin_mux_reg[40];

// register access: there is no memory mapped hardware on the host, every access is discarded / reads 0
#define REG_WRITE(reg, val)                 ((void)(reg), (void)(val))
#define REG_READ(reg)                       ((void)(reg), 0u)
#define REG_SET_BIT(reg, bit)               ((void)(reg), (void)(bit))
#define REG_CLR_BIT(reg, bit)               ((void)(reg), (void)(bit))
#define REG_SET_FIELD(reg, field, val)      ((void)(reg), (void)(val))
#define REG_GET_FIELD(reg, field)           ((void)(reg), 0u)
#define WRITE_PERI_REG(reg, val)            ((void)(reg), (void)(val))
#define READ_PERI_REG(reg)                  ((void)(reg), 0u)
#define SET_PERI_REG_MASK(reg, mask)        ((void)(reg), (void)(mask))
#define CLEAR_PERI_REG_MASK(reg, mask)      ((void)(reg), (void)(mask))
#define SET_PERI_REG_BITS(reg, bit_map, value, shift) ((void)(reg), (void)(value))
#define GET_PERI_REG_MASK(reg, mask)        ((void)(reg), 0u)
// the DPORT clock enable / reset registers are emulated: they start and stop the I2S devices
void emu_dportSet(uint32_t reg, uint32_t mask);
void emu_dportClear(uint32_t reg, uint32_t mask);
#define DPORT_SET_PERI_REG_MASK(reg, mask)  emu_dportSet((reg), (mask))
#define DPORT_CLEAR_PERI_REG_MASK(reg, mask) emu_dportClear((reg), (mask))
#define DPORT_REG_WRITE(reg, val)           ((void)(reg), (void)(val))
#define DPORT_REG_READ(reg)                 ((void)(reg), 0u)
#define DPORT_READ_PERI_REG(reg)            ((void)(reg), 0u)
#define DPORT_WRITE_PERI_REG(reg, val)      ((void)(reg), (void)(val))

#define DPORT_PERIP_CLK_EN_REG  1
#define DPORT_PERIP_RST_EN_REG  2
#define DPORT_I2S0_CLK_EN       (1 << 4)
#define DPORT_I2S1_CLK_EN       (1 << 21)
#define DPORT_I2S0_RST          (1 << 4)
#define DPORT_I2S1_RST          (1 << 21)
#define DPORT_UART_CLK_EN       (1 << 2)
#define DPORT_UART1_CLK_EN      (1 << 5)
#define DPORT_UART2_CLK_EN      (1 << 23)
#define DPORT_UART_RST          (1 << 2)
#define DPORT_UART1_RST         (1 << 5)
#define DPORT_UART2_RST         (1 << 23)

#define I2S_OUT_DATA_BURST_EN   (1 << 11)
#define I2S_OUTDSCR_BURST_EN    (1 << 10)


///////////////////////////////////////////////////////////////////////////////////////////////////
// DMA linked list descriptor

typedef struct lldesc_s {
  volatile uint32_t size   : 12,
                    length : 12,
                    offset : 5,
                    sosf   : 1,
                    eof    : 1,
                    owner  : 1;
  volatile uint8_t * buf;
  union {
    volatile uint32_t empty;
    struct {
      struct lldesc_s * stqe_next;
    } qe;
  };
} lldesc_t;


///////////////////////////////////////////////////////////////////////////////////////////////////
// I2S

typedef volatile struct i2s_dev_s {
  uint32_t reserved_0;
  uint32_t reserved_4;
  volatile uint32_t conf_single_data;
  union {
    struct {
      uint32_t tx_reset : 1;
      uint32_t rx_reset : 1;
      uint32_t tx_fifo_reset : 1;
      uint32_t rx_fifo_reset : 1;
      uint32_t tx_start : 1;
      uint32_t rx_start : 1;
      uint32_t tx_slave_mod : 1;
      uint32_t rx_slave_mod : 1;
      uint32_t tx_right_first : 1;
      uint32_t rx_right_first : 1;
      uint32_t tx_msb_shift : 1;
      uint32_t rx_msb_shift : 1;
      uint32_t tx_short_sync : 1;
      uint32_t rx_short_sync : 1;
      uint32_t tx_mono : 1;
      uint32_t rx_mono : 1;
      uint32_t tx_msb_right : 1;
      uint32_t rx_msb_right : 1;
      uint32_t sig_loopback : 1;
      uint32_t reserved19 : 13;
    };
    volatile uint32_t val;
  } conf;
  union {
    struct {
      uint32_t rx_take_data : 1;
      uint32_t tx_put_data : 1;
      uint32_t rx_wfull : 1;
      uint32_t rx_rempty : 1;
      uint32_t tx_wfull : 1;
      uint32_t tx_rempty : 1;
      uint32_t rx_hung : 1;
      uint32_t tx_hung : 1;
      uint32_t in_done : 1;
      uint32_t in_suc_eof : 1;
      uint32_t in_err_eof : 1;
      uint32_t out_done : 1;
      uint32_t out_eof : 1;
      uint32_t in_dscr_err : 1;
      uint32_t out_dscr_err : 1;
      uint32_t in_dscr_empty : 1;
      uint32_t out_total_eof : 1;
      uint32_t reserved17 : 15;
    };
    volatile uint32_t val;
  } int_raw, int_st, int_ena, int_clr;
  union {
    struct {
      uint32_t tx_bck_in_delay : 2;
      uint32_t tx_ws_in_delay : 2;
      uint32_t rx_bck_in_delay : 2;
      uint32_t rx_ws_in_delay : 2;
      uint32_t rx_sd_in_delay : 2;
      uint32_t tx_bck_out_delay : 2;
      uint32_t tx_ws_out_delay : 2;
      uint32_t tx_sd_out_delay : 2;
      uint32_t rx_ws_out_delay : 2;
      uint32_t rx_bck_out_delay : 2;
      uint32_t tx_dsync_sw : 1;
      uint32_t rx_dsync_sw : 1;
      uint32_t data_enable_delay : 2;
      uint32_t tx_bck_in_inv : 1;
      uint32_t reserved25 : 7;
    };
    volatile uint32_t val;
  } timing;
  union {
    struct {
      uint32_t rx_data_num : 6;
      uint32_t tx_data_num : 6;
      uint32_t dscr_en : 1;
      uint32_t tx_fifo_mod : 3;
      uint32_t rx_fifo_mod : 3;
      uint32_t tx_fifo_mod_force_en : 1;
      uint32_t rx_fifo_mod_force_en : 1;
      uint32_t reserved21 : 11;
    };
    volatile uint32_t val;
  } fifo_conf;
  volatile uint32_t rx_eof_num;
  volatile uint32_t conf_single_data2;
  union {
    struct {
      uint32_t tx_chan_mod : 3;
      uint32_t rx_chan_mod : 2;
      uint32_t reserved5 : 27;
    };
    volatile uint32_t val;
  } conf_chan;
  struct {
    volatile uintptr_t addr;      // descriptor address (64 bit on the host)
    volatile uint32_t  stop;
    volatile uint32_t  start;
    volatile uint32_t  restart;
    volatile uint32_t  park;
  } out_link;
  struct {
    volatile uintptr_t addr;
    volatile uint32_t  stop;
    volatile uint32_t  start;
    volatile uint32_t  restart;
    volatile uint32_t  park;
  } in_link;
  volatile uintptr_t out_eof_des_addr;
  volatile uintptr_t in_eof_des_addr;
  volatile uintptr_t out_eof_bfr_des_addr;
  union {
    struct {
      uint32_t in_rst : 1;
      uint32_t out_rst : 1;
      uint32_t ahbm_fifo_rst : 1;
      uint32_t ahbm_rst : 1;
      uint32_t out_loop_test : 1;
      uint32_t in_loop_test : 1;
      uint32_t out_auto_wrback : 1;
      uint32_t out_no_restart_clr : 1;
      uint32_t out_eof_mode : 1;
      uint32_t outdscr_burst_en : 1;
      uint32_t indscr_burst_en : 1;
      uint32_t out_data_burst_en : 1;
      uint32_t check_owner : 1;
      uint32_t mem_trans_en : 1;
      uint32_t reserved14 : 18;
    };
    volatile uint32_t val;
  } lc_conf;
  union {
    struct {
      uint32_t tx_pcm_conf : 3;
      uint32_t tx_pcm_bypass : 1;
      uint32_t rx_pcm_conf : 3;
      uint32_t rx_pcm_bypass : 1;
      uint32_t tx_stop_en : 1;
      uint32_t tx_zeros_rm_en : 1;
      uint32_t reserved10 : 22;
    };
    volatile uint32_t val;
  } conf1;
  union {
    struct {
      uint32_t camera_en : 1;
      uint32_t lcd_tx_wrx2_en : 1;
      uint32_t lcd_tx_sdx2_en : 1;
      uint32_t data_enable_test_en : 1;
      uint32_t data_enable : 1;
      uint32_t lcd_en : 1;
      uint32_t ext_adc_start_en : 1;
      uint32_t inter_valid_en : 1;
      uint32_t reserved8 : 24;
    };
    volatile uint32_t val;
  } conf2;
  union {
    struct {
      uint32_t clkm_div_num : 8;
      uint32_t clkm_div_b : 6;
      uint32_t clkm_div_a : 6;
      uint32_t clk_en : 1;
      uint32_t clka_en : 1;
      uint32_t reserved22 : 10;
    };
    volatile uint32_t val;
  } clkm_conf;
  union {
    struct {
      uint32_t tx_bck_div_num : 6;
      uint32_t rx_bck_div_num : 6;
      uint32_t tx_bits_mod : 6;
      uint32_t rx_bits_mod : 6;
      uint32_t reserved24 : 8;
    };
    volatile uint32_t val;
  } sample_rate_conf;
  union {
    struct {
      uint32_t tx_pdm_en : 1;
      uint32_t rx_pdm_en : 1;
      uint32_t pcm2pdm_conv_en : 1;
      uint32_t pdm2pcm_conv_en : 1;
      uint32_t reserved4 : 28;
    };
    volatile uint32_t val;
  } pdm_conf;
  volatile uint32_t state;
} i2s_dev_t;

extern i2s_dev_t I2S0;
extern i2s_dev_t I2S1;


///////////////////////////////////////////////////////////////////////////////////////////////////
// FRC timer registers (not available)

#define FRC_TIMER_LOAD_REG(i)    0
#define FRC_TIMER_COUNT_REG(i)   0
#define FRC_TIMER_CTRL_REG(i)    0
#define FRC_TIMER_INT_REG(i)     0
#define FRC_TIMER_ENABLE         (1 << 7)

#ifdef __cplusplus
}
#endif
