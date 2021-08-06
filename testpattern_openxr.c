#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_reflection.h>
#include <vulkan/vulkan.h>
#include <openxr/openxr_platform.h>
#define PROGRAM_VERSION 0;

static volatile int running = 1;

int init_openxr_instance(XrInstance *instance_ptr){
     XrInstanceCreateInfo create_info;
     create_info.type = XR_TYPE_INSTANCE_CREATE_INFO;
     create_info.createFlags = 0;
     strncpy(create_info.applicationInfo.applicationName, "OpenXR Test Pattern", XR_MAX_APPLICATION_NAME_SIZE);
     create_info.applicationInfo.applicationVersion = PROGRAM_VERSION;
     create_info.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;

     //Enable Vulkan
     const char* graphics_api_extension_name = "XR_KHR_vulkan_enable";
     //An array of 1! So, just a pointer. Right? 
     create_info.enabledExtensionNames = &graphics_api_extension_name;
     create_info.enabledExtensionCount = 1;

     //Needs to be set to 0 to avoid being random values
     create_info.enabledApiLayerCount = 0;
     //Set first character to 0 to avoid uninitialised value errors
     create_info.applicationInfo.engineName[0] = '\0';
     //Make sure anything unused is null, as the uninitialised variables seem to be having trouble in Monado
     create_info.enabledApiLayerNames = NULL;

     //Also change next to null, and everything else I can think of, as it still happens
     create_info.next = NULL;
     create_info.applicationInfo.engineVersion = 0;
     
     XrResult result = xrCreateInstance(&create_info, instance_ptr);
     if (XR_FAILED(result)){
	  fprintf(stderr, "Could not initialise instance due to error %d\n", result);
	  return 1;
     }
}

int destroy_openxr_instance(XrInstance *instance_ptr){
     fprintf(stderr, "Destroying OpenXR instance...\n");
     if(XR_FAILED(xrDestroyInstance(*instance_ptr))){
	  fprintf(stderr, "Could not destroy instance.\n");
	  return 1;
     }
}

int create_openxr_system(XrInstance *instance_ptr, XrSystemId *system_id){
     fprintf(stderr, "In creating system info function...\n");
     XrSystemGetInfo get_info;
     get_info.type = XR_TYPE_SYSTEM_GET_INFO;
     get_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
     if(XR_FAILED(xrGetSystem(*instance_ptr, &get_info, system_id))){
	  fprintf(stderr, "Could not get system");
	  return 1;
     }
     //Doesn't really seem to work like I would expect; system_id is apparently a pointer to a pointer to a pointer??
     //So, probably not using this. 
     //fprintf(stderr, "System ID: %lu\n", &system_id);
}

int initialise_openxr_session(XrInstance *instance_ptr, XrSystemId system_id, XrSession *xr_session){
     XrSessionCreateInfo create_info;
     create_info.type = XR_TYPE_SESSION_CREATE_INFO;
     create_info.next = NULL;
     create_info.createFlags = 0;
     //Maybe create_openxr_system should be merged here?
     create_info.systemId = system_id;
}

void *prepare_openxr (void *openxr_prepare_struct);

void *prepare_vulkan (void *vulkan_prepare_struct);

void *prepare_fusion1 (void *prepare_fusion1_struct);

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
     fprintf(stderr, "Creating system info...\n");
     XrSystemId xr_system_id;
     if(create_openxr_system(&xr_instance, &xr_system_id)){
	  exit(EXIT_FAILURE);
     }

     // Initialise Vulkan
     // Almost certainly will run at the same time as the first stages of initialising OpenXr
     // But for now, let's map it out so we know what we can initialise at the same time
     
     //"Subsequently a call is made to create buffers into which the application will render one or more views using the appropriate graphics APIs for the platform. "
     //create_openxr_buffers();

     
     //"Finally calls are made to create a session and begin the application’s XR rendering loop."
     //XrSession xr_session;
     //if(initialise_openxr_session(&xr_instance, xr_system_id, &xr_session)){
	  //exit(EXIT_FAILURE);
     //}

     
     //while (running) {
	  //Process events. 
	  
     //}

     // Clean up
     destroy_openxr_instance(&xr_instance);
}
