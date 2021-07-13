#include <stdio.h>
#include <stdlib.h>
#include <openxr.h>

static volatile int running = 1;

int main (int argc, char **argv) {
     //Initialise OpenXR
     //Quotes from https://www.khronos.org/registry/OpenXR/specs/1.0/html/xrspec.html#_the_programmers_view_of_openxr
     //"A typical OpenXR program begins with a call to create an instance which establishes a connection to a runtime. "
     create_openxr_instance();
     //"Then a call is made to create a system which selects for use a physical display and a subset of input, tracking, and graphics devices. "
     create_openxr_system();
     //"Subsequently a call is made to create buffers into which the application will render one or more views using the appropriate graphics APIs for the platform. "
     create_openxr_buffers();
     
     //"Finally calls are made to create a session and begin the application’s XR rendering loop."
     initialise_openxr_session();
     
     while (running) {
	  //Process events. 
	  
     }
}
