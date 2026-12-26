/* the in-ROM bot: game/cps2/bot.c (bot_demo_pad in every build: the attract's demo; the rest -DBOT builds) */
unsigned bot_demo_pad(unsigned slot);   /* the hunt's keys for a live player slot, active high: R L D U B1 B2 B3 */
void bot_frame(void);
unsigned bot_in0(void);
unsigned bot_in1(void);
unsigned bot_in2(void);
unsigned bot_in2_continue(unsigned t);
