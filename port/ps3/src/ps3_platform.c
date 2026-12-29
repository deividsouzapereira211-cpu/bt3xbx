#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <io/pad.h>
#include "gs_internal.h"
#include "gs_draw.h"

int Port_PadConnected(int socket) {
    padInfo padinfo;
    if (socket < 0 || socket >= 2) return 0;
    ioPadGetInfo(&padinfo);
    return padinfo.status[socket] ? 1 : 0;
}

int Port_PadRead(int socket, unsigned char *data) {
    padInfo padinfo;
    padData paddata;
    uint8_t b0 = 0xFF, b1 = 0xFF;
    int i;
    if (socket < 0 || socket >= 2) return 0;
    ioPadGetInfo(&padinfo);
    if (!padinfo.status[socket]) return 0;
    if (ioPadGetData(socket, &paddata) != 0 || paddata.len == 0) return 0;
    if (paddata.BTN_SELECT)   b0 &= ~(1 << 0);
    if (paddata.BTN_L3)       b0 &= ~(1 << 1);
    if (paddata.BTN_R3)       b0 &= ~(1 << 2);
    if (paddata.BTN_START)    b0 &= ~(1 << 3);
    if (paddata.BTN_UP)       b0 &= ~(1 << 4);
    if (paddata.BTN_RIGHT)    b0 &= ~(1 << 5);
    if (paddata.BTN_DOWN)     b0 &= ~(1 << 6);
    if (paddata.BTN_LEFT)     b0 &= ~(1 << 7);
    if (paddata.BTN_L2)       b1 &= ~(1 << 0);
    if (paddata.BTN_R2)       b1 &= ~(1 << 1);
    if (paddata.BTN_L1)       b1 &= ~(1 << 2);
    if (paddata.BTN_R1)       b1 &= ~(1 << 3);
    if (paddata.BTN_TRIANGLE) b1 &= ~(1 << 4);
    if (paddata.BTN_CIRCLE)   b1 &= ~(1 << 5);
    if (paddata.BTN_CROSS)    b1 &= ~(1 << 6);
    if (paddata.BTN_SQUARE)   b1 &= ~(1 << 7);
    data[0] = b0;
    data[1] = b1;
    data[2] = (uint8_t)(paddata.ANA_R_H & 0xFF);
    data[3] = (uint8_t)(paddata.ANA_R_V & 0xFF);
    data[4] = (uint8_t)(paddata.ANA_L_H & 0xFF);
    data[5] = (uint8_t)(paddata.ANA_L_V & 0xFF);
    for (i = 6; i < 18; i++) data[i] = 0;
    return 1;
}

int gPortMenuMode = 0, gPortResim = 0, gPortMusicPercent = 100, gPortSePercent = 100;
void Port_UnpackCheck(const char *where) { (void)where; }
void Port_Trace(unsigned vblanks) { if ((vblanks % 60) == 0) printf("[BT3-PS3] VBlank %u\n", vblanks); }
void Port_SessionPoll(void) {}
void Port_LobbyAuto(void) {}
int Port_NetSession(void) { return 0; }
int Port_NetWarp(void) { return 0; }
int Port_NetResim(void) { return 0; }
int Port_NetActive(void) { return 0; }
void Port_NetInput(int player, unsigned char *data) { (void)player; (void)data; }
void Port_NetBeginTick(unsigned tick) { (void)tick; }
void Port_SyncTest(unsigned vblank) { (void)vblank; }
void Port_StateTouch(void *p, unsigned long n) { (void)p; (void)n; }
void Port_AudioRefresh(void) {}
void Port_NameFontSheets(int stage, int song, int songLit) { (void)stage; (void)song; (void)songLit; }
