#include "remote_device.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
static portMUX_TYPE device_mux = portMUX_INITIALIZER_UNLOCKED;
static remote_device_state_t device_state;
static remote_device_request_t device_request;
static bool queued;

bool remote_device_submit(const remote_device_request_t *request, uint32_t *sequence)
{
    portENTER_CRITICAL(&device_mux);
    bool ok = device_state.ready && !device_state.busy;
    if (ok) {
        device_request = *request;
        queued = device_state.busy = true;
        device_state.error = 0;
        *sequence = ++device_state.sequence;
    }
    portEXIT_CRITICAL(&device_mux);
    return ok;
}
bool remote_device_take(remote_device_request_t *request)
{
    portENTER_CRITICAL(&device_mux);
    bool ok = queued;
    if (ok) { *request=device_request; memset(&device_request,0,sizeof(device_request)); queued=false; }
    portEXIT_CRITICAL(&device_mux);
    return ok;
}
void remote_device_complete(int error)
{
    portENTER_CRITICAL(&device_mux);
    device_state.busy=false; device_state.error=error;
    portEXIT_CRITICAL(&device_mux);
}
void remote_device_publish(const remote_device_state_t *state)
{
    portENTER_CRITICAL(&device_mux);
    uint32_t seq=device_state.sequence;
    bool busy=device_state.busy;
    int error=device_state.error;
    device_state=*state;
    device_state.sequence=seq; device_state.busy=busy; device_state.error=error;
    portEXIT_CRITICAL(&device_mux);
}
void remote_device_snapshot(remote_device_state_t *state)
{
    portENTER_CRITICAL(&device_mux); *state=device_state; portEXIT_CRITICAL(&device_mux);
}
void remote_device_cancel(void)
{
    portENTER_CRITICAL(&device_mux);
    if (queued) {queued=false; device_state.busy=false; device_state.error=0x103;}
    memset(&device_request,0,sizeof(device_request));
    portEXIT_CRITICAL(&device_mux);
}
