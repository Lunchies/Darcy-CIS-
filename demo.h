#ifndef DCYC_DEMO_H
#define DCYC_DEMO_H
/* Demo mode: the system as it boots from a USB stick on an unknown computer. It is chosen when the image is built
 * (the *-demo images carry a kernel that calls demo_set(1) first thing), never guessed at run time. In demo mode:
 *  - no disk is ever probed or touched (no ATA access at all): everything lives in the RAM disk and is lost at power off;
 *  - a CPU exception does not leave a dead screen: the panic screen counts down and restarts the machine. */
void demo_set(int on);
int  demo_mode(void);
#endif
