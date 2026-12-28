/* Glue between OpenGD77 HR-C6000 DMR path and the DMRA AES-256 module.
 * Always compiled in; the RX/TX hooks are no-ops until an encrypted call is active. */
#ifndef DMR_AES_HOOK_H
#define DMR_AES_HOOK_H
#include <stdint.h>
void dmrAesInit(void);   /* zero AES state at boot (.ccmram is not startup-initialized) */
void dmrAesLoadKeys(void);
int  dmrAesStoreKey(uint8_t keyId, const uint8_t *key32);
/* S6 1.3.44: MOTOTRBO Basic and Vertex Enhanced Privacy (crypto/s6_privacy.h) */
int     dmrAesStoreTypedKey(uint8_t keyId, uint8_t type, const uint8_t *value32); /* 'C' 0x87 */
uint8_t dmrKeyPrivType(uint8_t keyId);  /* 0x10 / 0x11 / 0x12 for a loaded key of those types, else 0 (ISR-safe) */
int     dmrPrivTxStart(uint8_t keyId);  /* after dmrAesTxStart(0, 0): 1 = engaged */
int     dmrPrivTxActive(void);
uint8_t dmrPrivRxKeyId(void);           /* HR-C6000.c: the receiving channel's key (0 on an SPDR channel) */
/* S6 1.3.46: TYT Basic (0x12) works on the 27-byte burst, not on the 49 voice bits */
int     dmrPrivTxTytBasic(void);        /* the call being sent is TYT Basic: its LC says FID 0x00 / SO 0x00 */
void    dmrPrivTxBurst(uint8_t *ambe27); /* TX: XOR a TYT Basic burst (also the silence a late encoder leaves) */
void    dmrPrivRxBurst(uint8_t *ambe27); /* RX, timeslot ISR, as read from the chip: un-XOR on a TYT Basic channel */
/* On-radio key management (UI/main-loop context only — these do SPI-flash writes
 * that use osDelay, so they must NOT run from the CPS critical section). */
int      dmrAesClearKey(uint8_t keyId);      /* clear the stored key for keyId */
uint16_t dmrAesGetKeyMask(void);             /* bit k set => keyId k (1..15) has a stored key */
/* RX. Decryption is applied in the codec at the 49-bit decoded-AMBE layer
 * (dmrAesRxCodecFrame), NOT on the 27 raw FEC octets. The HR-C6000 ISR calls
 * dmrAesRxBurst(seq) per voice burst to advance the superframe/keystream offset;
 * codecDecode calls dmrAesRxCodecFrame per decoded AMBE frame. */
void dmrAesRxPI(const uint8_t *pi, int len);
void dmrAesRxBurst(int seq);                       /* per voice burst (seq 1..6) */
void dmrAesRxLateEntry(int seq, const uint8_t *ambe27); /* read Late-Entry MI bits from a burst */
uint8_t dmrAesRxKeyHint(void);  /* key id to try first on a late-entry bootstrap (the current channel's
                                 * key, else the global TX key), 0 = none; defined in HR-C6000.c, weak
                                 * default in the hook returns 0 */
void dmrAesRxCodecFrame(uint16_t *b49, int idxInBurst); /* per decoded AMBE frame (idx 0..2) */
void dmrAesRxEnd(void);
/* TX */
void dmrAesTxStart(uint8_t keyId, uint32_t miSeed);
int  dmrAesTxBuildPI(uint8_t *piOut7);
void dmrAesTxVoice(uint8_t *ambe, int seq);
void dmrAesTxCodecFrame(uint16_t *b49);            /* encrypt 49 AMBE params during encode */
void dmrAesTxStuffMI(uint16_t *b72);               /* stuff Late-Entry MI into post-ECC codeword */
void dmrAesTxSkipBurst(void);                      /* S6 1.3.4: a voice burst went out as plain silence (encoder late): 3 air frames to skip */
int  dmrAesTxActive(void);
int  dmrAesRxHeard(void); /* S6 1.5.1: 1 = the received call is heard, 0 = muted or not known yet */
int  dmrAesRxKnownMuted(void); /* S6 1.5.1: known to be muted (for the scan's watched channel) */
uint8_t dmrAesRxCallKeyId(void); /* S6 1.5.2 */
int  dmrAesRxEncryptedSeen(void); /* S6 1.5.2 */
int  dmrAesRxClearSeen(void);
uint8_t dmrAesRxAllowed(void);
uint8_t dmrRxChannelKeyed(void); /* S6 1.5.1: the receiving channel names a key: what is not decrypted there is silence */
void dmrAesRxHoldTunedKey(void);    /* S6 1.3.22: the receive side keeps the tuned channel's key ... */
void dmrAesRxReleaseTunedKey(void); /* ... while the zone scan's screen code has another channel in currentChannelData */
uint8_t dmrAesTxKeyMissing(void); /* TYT project: the channel's key is not in the radio, a call would go out in clear */
/* S6 1.3.42: HR-C6000.c, the keyed-channel guard and the transmission's state for the key icon */
#include <stdbool.h>
bool hrc6000KeyedTxRefusedTake(void);
bool hrc6000SpdrRestartRefusedTake(void); // S6 1.5.2: and it was an SPDR call that had sent voice already ("SPDR Error")
uint8_t hrc6000TxEncState(void);
int  dmrAesRxState(void);   /* 0 = clear, 1 = the received call is being decrypted, 2 = it is encrypted and no key fits */
uint8_t dmrAesUiState(void); /* what the screen shows: 0 clear, 1 encrypted (TX is / will be, or RX decrypting), 2 RX encrypted without a key */
void dmrAesTxEnd(void);
int  dmrAesTxEmbSb(uint8_t out4[4]);               /* burst-F EMB Late-Entry Single Block (alg/key) */
#ifdef DMR_AES_DIAG_PATTERN
int  dmrAesDiagPattern(uint16_t *b49);             /* DIAGNOSTIC: inject known params, returns 1 */
#endif
#ifdef DMR_AES_DIAG_ENCPAT
int  dmrAesDiagConstPattern(uint16_t *b49);        /* DIAGNOSTIC: constant known plaintext (then encrypted) */
#endif
#ifdef DMR_AES_DIAG_RX
void dmrAesDiagRxMark(uint8_t type);               /* DIAGNOSTIC: log an RX event (3=LCRESET 4=RXEND) */
void dmrAesDiagLateEntry(uint8_t slotState, uint8_t gatePassed); /* DIAGNOSTIC: chip late-entry int (reg0x82 b4) fired */
void dmrAesResetRxDiag(void);                      /* DIAGNOSTIC: clear the RX event ring */
int  dmrAesGetRxDiag(uint8_t *out, int max);       /* DIAGNOSTIC: snapshot the RX event ring */
void dmrAesDiagCapArm(void);                       /* DIAGNOSTIC: arm one-superframe raw-burst capture */
int  dmrAesGetCapData(uint8_t *out, int max);      /* DIAGNOSTIC: dump the captured raw bursts */
#endif
#endif
