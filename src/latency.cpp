#include "latency.h"

#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <math.h>

#include "log.h"

namespace lat {

static const uint8_t  kSamples   = 5;
static const int32_t  kTimeoutMs = 300;
static const uint32_t kGapMs     = 30;

struct Target {
  IPAddress ip;
  uint16_t  port;
};

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static Result  s_result;
static bool    s_req = false;
static bool    s_started = false;

static bool sameTarget(const Target *list, int n, const IPAddress &ip, uint16_t port) {
  for (int i = 0; i < n; i++) {
    if (list[i].ip == ip && list[i].port == port) return true;
  }
  return false;
}

/* 上游 DNS 53/TCP → 网关 80 → 公共 223.5.5.5:443，谁先成功用谁 */
static int buildTargets(Target *out) {
  int n = 0;

  for (int i = 0; i < 2; i++) {
    IPAddress a = WiFi.dnsIP(i);
    if (a != IPAddress(0, 0, 0, 0) && !sameTarget(out, n, a, 53)) {
      out[n++] = {a, 53};
    }
  }

  IPAddress g = WiFi.gatewayIP();
  if (g != IPAddress(0, 0, 0, 0) && !sameTarget(out, n, g, 80)) {
    out[n++] = {g, 80};
  }

  IPAddress pub(223, 5, 5, 5);
  if (!sameTarget(out, n, pub, 443)) {
    out[n++] = {pub, 443};
  }
  return n;
}

static void measureTarget(const Target &t, Result &r) {
  float vals[kSamples];
  uint8_t ok = 0;
  uint8_t attempts = 0;

  for (uint8_t i = 0; i < kSamples; i++) {
    WiFiClient c;
    uint32_t t0 = micros();
    bool connected = c.connect(t.ip, t.port, kTimeoutMs) != 0;
    uint32_t dt = micros() - t0;
    c.stop();

    attempts++;
    if (!connected) break;

    vals[ok++] = (float)dt / 1000.0f;
    delay(kGapMs);
  }

  r.attempts = attempts;
  r.samples  = ok;
  r.port     = t.port;
  snprintf(r.target, sizeof(r.target), "%s:%u", t.ip.toString().c_str(),
           (unsigned)t.port);

  if (ok == 0) return;

  float mn = vals[0], mx = vals[0], sum = 0, jitter = 0;
  for (uint8_t i = 0; i < ok; i++) {
    if (vals[i] < mn) mn = vals[i];
    if (vals[i] > mx) mx = vals[i];
    sum += vals[i];
    if (i) jitter += fabsf(vals[i] - vals[i - 1]);
  }

  r.minMs    = mn;
  r.maxMs    = mx;
  r.avgMs    = sum / (float)ok;
  r.jitterMs = (ok > 1) ? (jitter / (float)(ok - 1)) : 0.0f;
}

static void latencyTask(void *) {
  for (;;) {
    bool req = false;
    portENTER_CRITICAL(&s_mux);
    req = s_req;
    s_req = false;
    portEXIT_CRITICAL(&s_mux);

    if (!req) {
      delay(50);
      continue;
    }

    Result r;

    if (WiFi.status() != WL_CONNECTED) {
      r.state = LAT_FAILED;
      snprintf(r.target, sizeof(r.target), "%s", "上游未连接");
    } else {
      Target targets[4];
      int n = buildTargets(targets);
      r.state = LAT_FAILED;

      for (int i = 0; i < n; i++) {
        Result tmp;
        measureTarget(targets[i], tmp);
        if (tmp.samples > 0) {
          tmp.state = LAT_DONE;
          r = tmp;
          break;
        }
      }

      if (r.state != LAT_DONE && n == 0) {
        snprintf(r.target, sizeof(r.target), "%s", "无可用目标");
      } else if (r.state != LAT_DONE) {
        snprintf(r.target, sizeof(r.target), "%s", "所有目标不可达");
      }
    }

    portENTER_CRITICAL(&s_mux);
    s_result = r;
    portEXIT_CRITICAL(&s_mux);

    LOGI("lat", "延迟测试 %s：%s %u/%u %.1f/%.1f/%.1f ms",
         r.state == LAT_DONE ? "完成" : "失败", r.target,
         (unsigned)r.samples, (unsigned)r.attempts,
         r.minMs, r.avgMs, r.maxMs);

    delay(50);
  }
}

void start() {
  if (s_started) return;
  BaseType_t ok = xTaskCreatePinnedToCore(latencyTask, "lat", 4096, nullptr, 1, nullptr, 0);
  if (ok == pdPASS) {
    portENTER_CRITICAL(&s_mux);
    s_started = true;
    portEXIT_CRITICAL(&s_mux);
  } else {
    LOGE("lat", "延迟测试任务创建失败");
    portENTER_CRITICAL(&s_mux);
    s_result.state = LAT_FAILED;
    snprintf(s_result.target, sizeof(s_result.target), "%s", "任务创建失败");
    portEXIT_CRITICAL(&s_mux);
  }
}

void beginTest() {
  portENTER_CRITICAL(&s_mux);
  if (!s_started) {
    s_result = Result();
    s_result.state = LAT_FAILED;
    snprintf(s_result.target, sizeof(s_result.target), "%s", "任务未启动");
    portEXIT_CRITICAL(&s_mux);
    return;
  }
  if (s_result.state == LAT_RUNNING) {
    portEXIT_CRITICAL(&s_mux);
    return;   // 已在测，避免重复任务互相覆盖
  }
  s_result = Result();
  s_result.state = LAT_RUNNING;
  s_req = true;
  portEXIT_CRITICAL(&s_mux);
}

Result result() {
  Result r;
  portENTER_CRITICAL(&s_mux);
  r = s_result;
  portEXIT_CRITICAL(&s_mux);
  return r;
}

}  // namespace lat
