#include "lifecycle.h"
#include <string.h>
int main(int argc,char **argv){
    if(argc!=2)return 2;
    if(!strcmp(argv[1],"daemon"))return daemon_main();
    if(!strcmp(argv[1],"poweroff"))return late_poweroff();
    if(!strcmp(argv[1],"reboot")||!strcmp(argv[1],"kexec")||!strcmp(argv[1],"halt"))return 0;
    return 2;
}
