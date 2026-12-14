// Pretend camera: frames are drawn by the sim from where the pretend mount points.
#pragma once
#include <Arduino.h>
#include <sys/time.h>
typedef enum { PIXFORMAT_GRAYSCALE = 2, PIXFORMAT_JPEG = 4 } pixformat_t;
typedef enum { FRAMESIZE_QVGA = 5, FRAMESIZE_VGA = 8, FRAMESIZE_SVGA = 9, FRAMESIZE_XGA = 10, FRAMESIZE_SXGA = 12 } framesize_t;
typedef enum { CAMERA_FB_IN_PSRAM, CAMERA_FB_IN_DRAM } camera_fb_location_t;
typedef enum { CAMERA_GRAB_WHEN_EMPTY, CAMERA_GRAB_LATEST } camera_grab_mode_t;
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define LEDC_CHANNEL_0 0
#define LEDC_TIMER_0 0
#define OV2640_PID 0x26
#define OV5640_PID 0x5640
typedef struct {
  int pin_pwdn, pin_reset, pin_xclk, pin_sccb_sda, pin_sccb_scl, pin_d7, pin_d6, pin_d5, pin_d4, pin_d3, pin_d2, pin_d1, pin_d0;
  int pin_vsync, pin_href, pin_pclk, xclk_freq_hz, ledc_timer, ledc_channel;
  pixformat_t pixel_format; framesize_t frame_size; int jpeg_quality; size_t fb_count;
  camera_fb_location_t fb_location; camera_grab_mode_t grab_mode;
} camera_config_t;
typedef struct { uint8_t* buf; size_t len; size_t width, height; pixformat_t format; struct timeval timestamp; } camera_fb_t;
typedef struct sensor_t {
  struct { uint16_t PID; } id;
  int (*set_exposure_ctrl)(sensor_t*, int);
  int (*set_aec2)(sensor_t*, int);
  int (*set_gain_ctrl)(sensor_t*, int);
  int (*set_agc_gain)(sensor_t*, int);
  int (*set_aec_value)(sensor_t*, int);
} sensor_t;
esp_err_t esp_camera_init(const camera_config_t*);
esp_err_t esp_camera_deinit();
camera_fb_t* esp_camera_fb_get();
void esp_camera_fb_return(camera_fb_t*);
sensor_t* esp_camera_sensor_get();
