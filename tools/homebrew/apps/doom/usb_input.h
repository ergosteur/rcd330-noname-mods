/* usb_input.c: USB keyboards and game controllers, and what each control means in the
 * game and in menus. */
#ifndef USB_INPUT_H
#define USB_INPUT_H
enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_FIRE, ACT_USE, ACT_ENTER, ACT_MENU, ACT_STRAFE_L, ACT_STRAFE_R,
       ACT_RUN, ACT_MAP, ACT_PREV, ACT_NEXT, ACT_N };
void push_key(int pressed, unsigned char doomkey);      /* doomgeneric_rcd330.c */
void usb_bind_keys(void);               /* set the engine's key bindings; call every frame */
void usb_action(int act, int down);     /* press or release an ACT_* */
int  usb_poll(long long now_ms);        /* read devices, look for new ones; how many are connected */
void usb_close(void);
#endif
