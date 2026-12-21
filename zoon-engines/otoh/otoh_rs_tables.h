/* otoh: the rim shot's and claves' constants, after measurements of TR-808 models (py/gen_rs.py). */
#define RS_HZ4_1     7234        /* IC21's resonance, 452.09 Hz (Q4) */
#define RS_HZ4_2     27489       /* IC20a's, 1718.03 Hz (Q4) */
#define RS_HZ4_HP    8655        /* the high-pass around Q63, 541.0 Hz (Q4) */
#define RS_HZ4_O     4080        /* the output's high-pass, 255.0 Hz (Q4) */
#define RS_PIQ_1     32387       /* pi / Q: IC21's Q 6.357 (Q16) */
#define RS_PIQ_2     15304       /* IC20a's Q 13.453 */
#define RS_PIQ_HP    119589      /* the high-pass' Q 1.722 */
#define RS_B1        12152       /* IC21's input gain, its gain at resonance (150.9) / 2Q (Q10) */
#define RS_B2        19339       /* IC20a's, (1016.3) / 2Q (Q9) */
#define RS_VD        1293        /* the diodes' drop, 0.631 V (Q11) */
#define RS_KIN1      5749        /* IC21's input divider, R302 / (R301 + R302) (Q15) */
#define RS_D1        31343       /* C111's edge decaying a sample (0.510 ms) (Q15) */
#define RS_A2K       4890        /* C114's spike, its area a volt over the diode: R311 / (R310 + R311) x tau (Q15) */
#define RS_NTRIG     81          /* the trig's length, samples (1.84 ms) */
#define RS_KCH       50460       /* C24's charge a 16-sample chunk through R107 (0.247 ms) (Q16) */
#define RS_UDIS      98234       /* C24's discharge through R108, 1 / (3.873 ms x 44.1 kHz) (Q24) */
#define RS_LK        7256        /* log2 of R108 x Q62's current, 2.536 V, in Q8 of Q27 volts */
#define RS_THK       4697        /* theta a Q8 log2 step: VT ln 2 / 256 (Q11 volts, Q15) */
#define RS_SDK       200         /* Q62's edge: 1 / 79.9 mV (Q15 a Q11 volt) */
#define RS_KF        22854       /* the collector's fall a half sample (9.5 us) (Q15) */
#define RS_G317      25600       /* R317 10k (Q8 uS) */
#define RS_G318      670         /* R318, 382.2k (Q8 uS) */
#define RS_G320      3078        /* R320, 83.2k (Q8 uS) */
#define RS_KC        4149        /* C120 (5.87 uF) charged a sample a Q8 uS, Q18 (Q20) */
#define RS_GH        -81843      /* the level (-0.03903 of full scale a volt) for the high-pass' gain (Q21) */
#define RS_A2        12672       /* the master's 22 kHz poles: a [0.193 0.613 0.193] FIR, 2 x its side tap (Q15) */
#define CL_HZ4       38759       /* the claves' tone, 2422.43 Hz (Q4) */
#define CL_U         40591       /* its decay, 1 / (9.372 ms x 44.1 kHz) (Q24) */
#define CL_TM        1420        /* the output's mute (Q74) after the hit, samples (32.2 ms) */
#define CL_MF        30338       /* its fast part a sample (13.0 samples) (Q15) */
#define CL_MS        32602       /* its slow part (197 samples) (Q15) */
#define CL_MM        2204        /* the slow part's share (-23.4 dB) (Q15) */
/* per accent (plain, ACCENT 0.5, ACCENT 1): CL's tone (Q15 of s_buf) and its phase at the hit (Q32); RS's C114 spike,
 * its area over the diode (vt - vd - vd ln(vt / vd)) x RS_A2K (Q11, the trig vt = 4.34 V + 9.88 V x the accent) */
static const int32_t s_rs_acc[3][5] = {
    { 3703, 956173865, 761, 0, 0 },
    { 8553, 935042169, 2125, 0, 0 },
    { 11592, 906717273, 3552, 0, 0 },
};
