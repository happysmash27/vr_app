#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openxr/openxr.h>
#include <openxr/openxr_reflection.h>
#define PROGRAM_VERSION 0;

static volatile int running = 1;

int init_openxr_instance(XrInstance *instance_ptr){
     XrInstanceCreateInfo create_info;
     create_info.type = XR_TYPE_INSTANCE_CREATE_INFO;
     create_info.createFlags = 0;
     //fprintf(stderr, "Create flags: %ld\n", create_info.createFlags);
     strncpy(create_info.applicationInfo.applicationName, "OpenXR Test Pattern", XR_MAX_APPLICATION_NAME_SIZE);
     create_info.applicationInfo.applicationVersion = PROGRAM_VERSION;
     create_info.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;

     create_info.next = NULL;
     create_info.enabledApiLayerCount = 0;
     create_info.enabledExtensionCount = 0;

     //XrInstanceProperties instance_properties;
     //instance_properties.type = XR_TYPE_INSTANCE_PROPERTIES;

     //xrGetInstanceProperties(
     
     XrResult result = xrCreateInstance(&create_info, instance_ptr);
     if (XR_FAILED(result)){
	  fprintf(stderr, "Could not initialise instance due to error %d\n", result);
	  return 1;
     }
}

int destroy_openxr_instance(XrInstance *instance){
     if(XR_FAILED(xrDestroyInstance(*instance))){
	  fprintf(stderr, "Could not destroy instance.\n");
	  return 1;
     }
}

int main (int argc, char **argv) {
     //Initialise OpenXR
     //Quotes from https://www.khronos.org/registry/OpenXR/specs/1.0/html/xrspec.html#_the_programmers_view_of_openxr
     //"A typical OpenXR program begins with a call to create an instance which establishes a connection to a runtime. "
     XrInstance xr_instance = XR_NULL_HANDLE;
     if(init_openxr_instance(&xr_instance)){
	  exit(EXIT_FAILURE);
     } else {
	  fprintf(stderr, "Instance created successfully.\n");
     }
     //"Then a call is made to create a system which selects for use a physical display and a subset of input, tracking, and graphics devices. "
     //create_openxr_system();
     //"Subsequently a call is made to create buffers into which the application will render one or more views using the appropriate graphics APIs for the platform. "
     //create_openxr_buffers();
     
     //"Finally calls are made to create a session and begin the application’s XR rendering loop."
     //initialise_openxr_session();
     
     //while (running) {
	  //Process events. 
	  
     //}
     destroy_openxr_instance(&xr_instance);
}
