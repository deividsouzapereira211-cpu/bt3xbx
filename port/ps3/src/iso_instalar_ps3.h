#ifndef PS3_ISO_INSTALAR_H
#define PS3_ISO_INSTALAR_H

#include "iso_conv.h"

#define PS3_ISO_DIR      "/dev_hdd0/game/BT3PS3000/USRDIR/"
#define PS3_ISO_ORIGEM   "/dev_hdd0/game/BT3PS3000/USRDIR/bt3.iso"
#define PS3_ISO_TEMP     "/dev_hdd0/game/BT3PS3000/USRDIR/bt3-ps3.tmp"
#define PS3_ISO_DESTINO  "/dev_hdd0/game/BT3PS3000/USRDIR/bt3-ps3.iso"

int  Ps3IsoInstalar_Executar(const char *origem, const char *dir_base, char *erro_out, unsigned erro_tam);
void Ps3IsoInstalar_Progresso(int *fase, unsigned *porcento);
void Ps3IsoInstalar_Contas(IcContas *c);
int  Ps3IsoInstalar_Limpar(const char *dir_base);

#endif
