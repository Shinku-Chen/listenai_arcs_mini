#ifndef __DPD_EST_LUNA_H__
#define __DPD_EST_LUNA_H__

#ifndef __DPD_EST_H__
typedef struct complexint32
{
    int32_t re;
    int32_t im;
}complexint32;

typedef struct complexint16
{
    int16_t re;
    int16_t im;
}complexint16;

typedef struct complexint64
{
    int64_t re;
    int64_t im;
}complexint64;
#endif

void luna_dpd_calc(complexint16 *iTxSignalVec, complexint16 *iFbSignalVec, complexint16 *cFbGain, int16_t *c21, int16_t *c22, complexint16 *cLegcyPara, complexint16 *cParaEst, int8_t pwr_idx, int8_t pwr_idx_iq, uint8_t iOrder, uint8_t iMem, uint8_t dpd_itr, uint8_t t);
#endif
