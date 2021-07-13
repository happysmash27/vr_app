#include <stdio.h>
#include <stdlib.h>
#include <openxr.h>

static volatile int running = 1;

int main (int argc, char **argv) {
     //Things to initialise
     create_openxr_instance();
     initialise_openxr_system();
     initialise_openxr_session();
     create_openxr_swapchains();

     //Things which must be repeated
     while (running) {
	  //Process events. 
	  
     }
}
