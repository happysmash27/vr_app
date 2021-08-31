#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
//#define XR_EXTENSION_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_reflection.h>
#define PROGRAM_VERSION 0;
#define PROGRAM_NAME "OpenXR Test Pattern"
#define ENGINE_NAME "\0"
#define ENGINE_VERSION 0

#define BROKEN_OPENXR_VERSION_COMPAT

static char *global_program_name;
//static int global_program_version;
//static char *global_engine_name;
//static int global_engine_version;

int init_stage = 0;

//Global timing so we can get our run time in other functions and threads
struct timespec start_time;
int start_time_get_failed;

struct vk_layers {
     uint32_t enabledLayerCount;
     const char* const* ppEnabledLayerNames;
};

struct vk_queue_index_list {
     int count;
     int graphics_queue_index;
     uint32_t *queueFamilyIndex;
     uint32_t *queueIndex;
};

void time_message(const char *message){
     if (!start_time_get_failed){
	  struct timespec my_time;
	  if (clock_gettime(CLOCK_MONOTONIC, &my_time)){
	       perror("clock_gettime failed");
	  } else {
	       uint64_t time_ellapsed_ms =
		    ((uint64_t)((my_time.tv_sec*1000)+(my_time.tv_nsec/1e6)))-
		    ((uint64_t)((start_time.tv_sec*1000)+(start_time.tv_nsec/1e6)));
	       fprintf(stderr, "%s at %lums. \n", message, time_ellapsed_ms);
	       return;
	  }
     }
     fprintf(stderr, "%s. \n", message);
}

void error_openxr_message(XrResult error, const char *message){
     fprintf(stderr, "Failed to %s due to OpenXR error %d\n", message, error);
}

void error_vulkan_message(VkResult error, const char *message){
     fprintf(stderr, "Failed to %s due to Vulkan error %d\n", message, error);
}

int init_openxr_instance(XrInstance *instance_ptr){
     XrInstanceCreateInfo create_info;
     create_info.type = XR_TYPE_INSTANCE_CREATE_INFO;
     create_info.createFlags = 0;
     strncpy(create_info.applicationInfo.applicationName, global_program_name, XR_MAX_APPLICATION_NAME_SIZE);
     create_info.applicationInfo.applicationVersion = PROGRAM_VERSION;
     create_info.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;

     //Enable Vulkan
     const char* graphics_api_extension_name = "XR_KHR_vulkan_enable2";
     //An array of 1! So, just a pointer. Right? 
     create_info.enabledExtensionNames = &graphics_api_extension_name;
     create_info.enabledExtensionCount = 1;

     //Needs to be set to 0 to avoid being random values
     create_info.enabledApiLayerCount = 0;
     //Set first character to 0 to avoid uninitialised value errors
     create_info.applicationInfo.engineName[0] = '\0';
     //Alternatively we can do this in the future:
     //strncpy(create_info.applicationInfo.engineName, global_engine_name, XR_MAX_ENGINE_NAME_SIZE);
     //Make sure anything unused is null, as the uninitialised variables seem to be having trouble in Monado
     create_info.enabledApiLayerNames = NULL;

     //Also change next to null, and everything else I can think of, as it still happens
     create_info.next = NULL;
     create_info.applicationInfo.engineVersion = ENGINE_VERSION;
     
     XrResult result = xrCreateInstance(&create_info, instance_ptr);
     if (XR_FAILED(result)){
	  error_openxr_message(result, "initialise OpenXR instance");
	  return 1;
     }
     return 0;
}

int destroy_openxr_instance(XrInstance *instance_ptr){
     fprintf(stderr, "Destroying OpenXR instance... \n");
     XrResult result = XR_FAILED(xrDestroyInstance(*instance_ptr));
     if(result){
	  error_openxr_message(result, "destroy instance");
	  return 1;
     }
     return 0;
}

int get_openxr_system_id(XrInstance *instance_ptr, XrSystemId *system_id){
     XrSystemGetInfo get_info;
     get_info.type = XR_TYPE_SYSTEM_GET_INFO;
     get_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
     XrResult result = XR_FAILED(xrGetSystem(*instance_ptr, &get_info, system_id));
     if(result){
	  error_openxr_message(result, "get OpenXR system ID");
	  return 1;
     }
     //Doesn't really seem to work like I would expect; system_id is apparently a pointer to a pointer to a pointer??
     //So, probably not using this. 
     //fprintf(stderr, "System ID: %lu\n", &system_id);

     return 0;
}

int init_vulkan_instance_fromxr(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
				struct vk_layers *vk_layers_ptr, VkInstance *vk_instance_ptr){

     // Return variables
     XrResult xr_result;
     VkResult vk_result;

     
     //Function pointers
     PFN_xrGetVulkanGraphicsRequirements2KHR xrGetVulkanGraphicsRequirements2KHR = NULL;
     xr_result = xrGetInstanceProcAddr(*xr_instance_ptr, "xrGetVulkanGraphicsRequirements2KHR", (PFN_xrVoidFunction*)&xrGetVulkanGraphicsRequirements2KHR);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get function pointer for xrGetVulkanGraphicsRequirements2KHR");
	  return 1;
     }

     PFN_xrCreateVulkanInstanceKHR xrCreateVulkanInstanceKHR = NULL;
     xr_result = xrGetInstanceProcAddr(*xr_instance_ptr, "xrCreateVulkanInstanceKHR", (PFN_xrVoidFunction*)&xrCreateVulkanInstanceKHR);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get function pointer for xrCreateVulkanInstanceKHR");
	  return 1;
     }

     time_message("Loaded function pointer for xrCreateVulkanInstanceKHR");
     
     // The requirements we can deal with
     // We haven't programmed the version number workaround needed for Vulkan 1.0 yet
     uint32_t min_vk_version = VK_API_VERSION_1_1;
     uint32_t max_target_vk_version = VK_API_VERSION_1_2;
     
     // Start writing our application info structure
     // This is needed for our create_info structure
     // We create it before determining the Vulkan versions our runtime support because we set the Vulkan version, which is part of this struct, in our version checking below
     VkApplicationInfo application_info;
     application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
     application_info.pNext = NULL;
     application_info.pApplicationName = global_program_name;
     application_info.applicationVersion = PROGRAM_VERSION;
     application_info.pEngineName = NULL;
     application_info.engineVersion = ENGINE_VERSION;

     // Get the version requirements of our runtime
     XrGraphicsRequirementsVulkanKHR xr_vk_requirements;
     xr_vk_requirements.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR;
     xr_vk_requirements.next = NULL;
     xr_result = xrGetVulkanGraphicsRequirements2KHR(*xr_instance_ptr, *xr_system_id, &xr_vk_requirements);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get Vulkan graphics requirements");
	  return 1;
     }     
     
     // Some logging
     fprintf(stderr, "Min Vulkan Version we support: %u.%u.%u\n",
	     VK_VERSION_MAJOR(min_vk_version),
	     VK_VERSION_MINOR(min_vk_version),
	     VK_VERSION_PATCH(min_vk_version));
     fprintf(stderr, "Max Vulkan Version we support: %u.%u.%u\n",
	     VK_VERSION_MAJOR(max_target_vk_version),
	     VK_VERSION_MINOR(max_target_vk_version),
	     VK_VERSION_PATCH(max_target_vk_version));
     fprintf(stderr, "Min Vulkan Version runtime supports: %u.%u.%u\n",
	     VK_VERSION_MAJOR(xr_vk_requirements.minApiVersionSupported),
	     VK_VERSION_MINOR(xr_vk_requirements.minApiVersionSupported),
	     VK_VERSION_PATCH(xr_vk_requirements.minApiVersionSupported));
     fprintf(stderr, "Max Vulkan Version runtime supports: %u.%u.%u\n",
	     VK_VERSION_MAJOR(xr_vk_requirements.maxApiVersionSupported),
	     VK_VERSION_MINOR(xr_vk_requirements.maxApiVersionSupported),
	     VK_VERSION_PATCH(xr_vk_requirements.maxApiVersionSupported));

     #ifndef BROKEN_OPENXR_VERSION_COMPAT
     // Are the requirements too new for us to keep up with or too old for our minimum requirements?
     // We will avoid varients for now as well, so we will include those in our version comparison too.
     // This part of the code is a bit of a mess so we are logging a lot in case we mis-calculate which versions we should use.
     if (xr_vk_requirements.maxApiVersionSupported < min_vk_version){
	  fprintf(stderr, "Error: Max Vulkan version supported by runtime %u.%u.%u is smaller than the minimum Vulkan version %u.%u.%u that we support. Shutting down. \n",
		  VK_VERSION_MAJOR(xr_vk_requirements.maxApiVersionSupported),
		  VK_VERSION_MINOR(xr_vk_requirements.maxApiVersionSupported),
		  VK_VERSION_PATCH(xr_vk_requirements.maxApiVersionSupported),
		  VK_VERSION_MAJOR(min_vk_version),
		  VK_VERSION_MINOR(min_vk_version),
		  VK_VERSION_PATCH(min_vk_version));
	  return 1;
	  // Too low max runtime version in OpenXR dealt with
     }
     application_info.apiVersion = max_target_vk_version;
     if (xr_vk_requirements.minApiVersionSupported > max_target_vk_version){
	  fprintf(stderr, "Warning: Minimum Vulkan version required, %u.%u.%u, is larger than the maximum Vulkan version this program was written for, %u.%u.%u! Using newer version. \n",
		  VK_VERSION_MAJOR(xr_vk_requirements.minApiVersionSupported),
		  VK_VERSION_MINOR(xr_vk_requirements.minApiVersionSupported),
		  VK_VERSION_PATCH(xr_vk_requirements.minApiVersionSupported),
		  VK_VERSION_MAJOR(max_target_vk_version),
		  VK_VERSION_MINOR(max_target_vk_version),
		  VK_VERSION_PATCH(max_target_vk_version));
	  application_info.apiVersion = xr_vk_requirements.minApiVersionSupported;
	  // Too high min runtime version in OpenXR dealt with
     } else if (xr_vk_requirements.maxApiVersionSupported < max_target_vk_version){
	  // What if the max version is under our max version, but min is over our min (checked in first if)?
	  application_info.apiVersion = xr_vk_requirements.maxApiVersionSupported;
	  fprintf(stderr, "Using Vulkan version %u.%u.%u\n",
		  VK_VERSION_MAJOR(application_info.apiVersion),
		  VK_VERSION_MINOR(application_info.apiVersion),
		  VK_VERSION_PATCH(application_info.apiVersion));
     } else {
	  // Maximum version is over than or equal to our max version. Let's use the highest version we have tested.
	  application_info.apiVersion = max_target_vk_version;
	  fprintf(stderr, "Using maximum API version we support, %u.%u.%u\n",
		  VK_VERSION_MAJOR(application_info.apiVersion),
		  VK_VERSION_MINOR(application_info.apiVersion),
		  VK_VERSION_PATCH(application_info.apiVersion));
     }
     #endif

     // Uh... Monado's "max version" is 0.0.1023, and min version 0.0.0
     // Also our check doesn't work properly. It seems the larger and smaller comparison, is reversed.
     // But, why check anyways, when our program will always fail with Monado's non-working version numbers?
     // Ignore checking
     // Just set it to a static value
     #ifdef BROKEN_OPENXR_VERSION_COMPAT
     application_info.apiVersion = VK_API_VERSION_1_2;
     #endif
     
     
     VkInstanceCreateInfo vk_create_info;
     vk_create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
     vk_create_info.pNext = NULL;
     vk_create_info.flags = 0;
     vk_create_info.pApplicationInfo = &application_info;
     vk_create_info.enabledLayerCount = vk_layers_ptr->enabledLayerCount;
     vk_create_info.ppEnabledLayerNames = vk_layers_ptr->ppEnabledLayerNames;
     vk_create_info.enabledExtensionCount = 0;
     vk_create_info.ppEnabledExtensionNames = NULL;

     const XrVulkanInstanceCreateInfoKHR xr_vk_create_info = {
	  .type = XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR,
	  .next = NULL,
	  .systemId = *xr_system_id,
	  .createFlags = 0,
	  .pfnGetInstanceProcAddr = &vkGetInstanceProcAddr,
	  .vulkanCreateInfo = &vk_create_info,
	  .vulkanAllocator = NULL
     };

     time_message("Creating Vulkan instance");
     xr_result = xrCreateVulkanInstanceKHR(*xr_instance_ptr, &xr_vk_create_info, vk_instance_ptr, &vk_result);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "initialise Vulkan instance");
	  if (vk_result<0){
	       error_vulkan_message(vk_result, "initialise Vulkan instance");
	  }
	  return 1;
     }
     if (vk_result<0){
	  error_vulkan_message(vk_result, "initialise Vulkan instance");
	  return 1;
     }
     return 0;
}

int destroy_vulkan_instance(VkInstance *instance_ptr){
     fprintf(stderr, "Destroying Vulkan instance... \n");
     vkDestroyInstance(*instance_ptr, NULL);
}

int get_vulkan_phys_device(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
			   VkInstance *vk_instance_ptr,  VkPhysicalDevice *vk_phys_device_ptr){
     //Return variables
     XrResult xr_result;
     
     // Function pointers
     PFN_xrGetVulkanGraphicsDevice2KHR xrGetVulkanGraphicsDevice2KHR = NULL;
     xr_result = xrGetInstanceProcAddr(*xr_instance_ptr, "xrGetVulkanGraphicsDevice2KHR", (PFN_xrVoidFunction*)&xrGetVulkanGraphicsDevice2KHR);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get function pointer for xrGetVulkanGraphicsDevice2KHR");
	  return 1;
     }
     
     XrVulkanGraphicsDeviceGetInfoKHR get_info = {
	  .type = XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR,
	  .next = NULL,
	  .systemId = *xr_system_id,
	  .vulkanInstance = *vk_instance_ptr
     };

     xr_result = xrGetVulkanGraphicsDevice2KHR(*xr_instance_ptr, &get_info, vk_phys_device_ptr);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "retrieve Vulkan physical device to use");
	  return 1;
     }
     return 0;
}

int create_vulkan_device(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
			 VkInstance *vk_instance_ptr,  VkPhysicalDevice *vk_phys_device_ptr,
			 struct vk_layers *vk_layers_ptr, VkDevice *vk_device_ptr,
			 struct vk_queue_index_list *vk_queue_index_list_ptr){

     // Return variables
     XrResult xr_result;
     VkResult vk_result;
     
     // Function pointers
     PFN_xrCreateVulkanDeviceKHR xrCreateVulkanDeviceKHR = NULL;
     xr_result = xrGetInstanceProcAddr(*xr_instance_ptr, "xrCreateVulkanDeviceKHR", (PFN_xrVoidFunction*)&xrCreateVulkanDeviceKHR);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get function pointer for xrCreateVulkanDeviceKHR");
	  return 1;
     }


     
     // Create vk_queue_create_info
     // Initial struct
     struct VkDeviceQueueCreateInfo vk_queue_create_info = {
	  .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .queueCount = 1
     };
     // Create queCount queues and set their priority to 7/8
     float queue_priorities[vk_queue_create_info.queueCount];
     vk_queue_create_info.pQueuePriorities = queue_priorities;
     for (int i=0; i<vk_queue_create_info.queueCount; i++){
	  queue_priorities[i] = 7/8;
     }
     //Get queue families available
     uint32_t queue_family_property_count;
     vkGetPhysicalDeviceQueueFamilyProperties(*vk_phys_device_ptr, &queue_family_property_count, NULL);
     time_message("Physical queue property count retrieved");
     VkQueueFamilyProperties queue_family_properties[queue_family_property_count];
     vkGetPhysicalDeviceQueueFamilyProperties(*vk_phys_device_ptr, &queue_family_property_count, queue_family_properties);
     time_message("Physical queue properties retrieved");
     //Find which queue family we should use and set it
     for (int i=0; i<queue_family_property_count; i++){
	  if(queue_family_properties[i].queueFlags|VK_QUEUE_GRAPHICS_BIT){
	       vk_queue_create_info.queueFamilyIndex = i;
	       fprintf(stderr, "Queue family index: %d\n", i);
	       break;
	  }
     }

     
     
     struct VkDeviceCreateInfo vk_device_create_info = {
	  .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .queueCreateInfoCount = 1,
	  .pQueueCreateInfos = &vk_queue_create_info,
	  .enabledLayerCount = vk_layers_ptr->enabledLayerCount,
	  .ppEnabledLayerNames = vk_layers_ptr->ppEnabledLayerNames,
	  .enabledExtensionCount = 0,
	  .ppEnabledExtensionNames = NULL,
	  .pEnabledFeatures = NULL
     };
     XrVulkanDeviceCreateInfoKHR xr_vk_device_create_info = {
	  .type = XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR,
	  .next = NULL,
	  .systemId = *xr_system_id,
	  .createFlags = 0,
	  .pfnGetInstanceProcAddr = &vkGetInstanceProcAddr,
	  .vulkanPhysicalDevice = *vk_phys_device_ptr,
	  .vulkanCreateInfo = &vk_device_create_info,
	  .vulkanAllocator = NULL
     };

     // Return device
     xr_result = xrCreateVulkanDeviceKHR(*xr_instance_ptr, &xr_vk_device_create_info, vk_device_ptr, &vk_result);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "create Vulkan device");
	  if (vk_result<0){
	       error_vulkan_message(vk_result, "initialise Vulkan instance");
	  }
	  return 1;
     }
     if (vk_result<0){
	  error_vulkan_message(vk_result, "initialise Vulkan instance");
	  return 1;
     }

     // Return queue indexes
     vk_queue_index_list_ptr->count = vk_queue_create_info.queueCount;
     vk_queue_index_list_ptr->graphics_queue_index = 0;
     vk_queue_index_list_ptr->queueFamilyIndex = malloc(sizeof(uint32_t)*vk_queue_index_list_ptr->count);
     vk_queue_index_list_ptr->queueIndex = malloc(sizeof(uint32_t)*vk_queue_index_list_ptr->count);
     for (int i=0; i<vk_queue_index_list_ptr->count; i++){
	  vk_queue_index_list_ptr->queueFamilyIndex[i] = vk_queue_create_info.queueFamilyIndex;
	  vk_queue_index_list_ptr->queueIndex[i] = i;
     }

     // Return 0
     return 0;
}

int destroy_vulkan_device(VkDevice *vk_device_ptr, struct vk_queue_index_list *vk_queue_index_list_ptr){
     fprintf(stderr, "Destroying Vulkan device... \n");
     free(vk_queue_index_list_ptr->queueFamilyIndex);
     free(vk_queue_index_list_ptr->queueIndex);
     vkDestroyDevice(*vk_device_ptr, NULL);
}

int initialise_openxr_vk_session(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id_ptr,
				 VkInstance *vk_instance_ptr, VkPhysicalDevice *vk_phys_device_ptr,
				 VkDevice *vk_device_ptr, struct vk_queue_index_list *vk_queue_index_list_ptr,
				 XrSession *xr_session_ptr){

     // Return variables
     XrResult xr_result;

     //Debug
     fprintf(stderr, "Queue family index: %d\n", vk_queue_index_list_ptr->queueFamilyIndex[vk_queue_index_list_ptr->graphics_queue_index]);
     
     struct XrGraphicsBindingVulkanKHR vk_graphics_binding = {
	  .type = XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR,
	  .next = NULL,
	  .instance = *vk_instance_ptr,
	  .physicalDevice = *vk_phys_device_ptr,
	  .device = *vk_device_ptr,
	  .queueFamilyIndex = vk_queue_index_list_ptr->queueFamilyIndex[vk_queue_index_list_ptr->graphics_queue_index],
	  .queueIndex = vk_queue_index_list_ptr->queueIndex[vk_queue_index_list_ptr->graphics_queue_index]
     };
     
     XrSessionCreateInfo xr_session_create_info = {
	  .type = XR_TYPE_SESSION_CREATE_INFO,
	  .next = &vk_graphics_binding,
	  .createFlags = 0,
	  .systemId = *xr_system_id_ptr
     };

     xr_result = xrCreateSession(*xr_instance_ptr, &xr_session_create_info, xr_session_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "initialise OpenXR session");
	  return 1;
     }
     return 0;
}

int destroy_openxr_session(XrSession *xr_session_ptr){

     // Return variables
     XrResult xr_result;
     
     fprintf(stderr, "Destroying OpenXR session... \n");
     xr_result = xrDestroySession(*xr_session_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "destroy OpenXR session");
	  return 1;
     }
     return 0;
}

int begin_openxr_session(XrSession *xr_session_ptr, XrViewConfigurationType xr_vct){

     // Return variables
     XrResult xr_result;
     
     struct XrSessionBeginInfo xr_session_begin_info = {
	  .type = XR_TYPE_SESSION_BEGIN_INFO,
	  .next = NULL,
	  .primaryViewConfigurationType = xr_vct
     };

     xr_result = xrBeginSession(*xr_session_ptr, &xr_session_begin_info);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "begin OpenXR session");
	  return 1;
     }
     return 0;
}

int end_openxr_session(XrSession *xr_session_ptr){

     // Return variables
     XrResult xr_result;
     
     xr_result = xrEndSession(*xr_session_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "end OpenXR session");
	  return 1;
     }
     return 0;
}

int close_openxr_session(XrSession *xr_session_ptr){
     
     // Return variables
     XrResult xr_result;

     xr_result = xrRequestExitSession(*xr_session_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "request end of OpenXR session");
	  return 1;
     }

     return end_openxr_session(xr_session_ptr);
}

int get_openxr_view_configuration_type(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
				       XrViewConfigurationType *output_vct){
     
     // Return variables
     XrResult xr_result;
     
     //Get number of view configuration
     uint32_t view_configuration_count;
     xr_result = xrEnumerateViewConfigurations(*xr_instance_ptr, *xr_system_id, 0, &view_configuration_count, NULL);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get view configuration count");
	  return 1;
     }
     fprintf(stdout, "%u view configurations available\n", view_configuration_count);

     //Get view configurations
     XrViewConfigurationType view_configuration_types[view_configuration_count];

     xr_result = xrEnumerateViewConfigurations(*xr_instance_ptr, *xr_system_id, view_configuration_count, &view_configuration_count, view_configuration_types);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "enumerate view configurations");
	  return 1;
     }

     for (int i=0; i<view_configuration_count; i++){
	  fprintf(stdout, "View configuration available: %u\n", view_configuration_types[i]);
     }

     fprintf(stdout, "Using view configuration type %u\n", view_configuration_types[0]);
     *output_vct = view_configuration_types[0];
     return 0;
}

struct xr_vcv_set{
     uint32_t view_count;
     //VCV = View Configuration View. Too long to write so shortening it. 
     XrViewConfigurationView *vcv;
};

int get_openxr_view_configuration_views(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
				       XrViewConfigurationType xr_vct,
				       struct xr_vcv_set *xr_vcv_set_ptr){
     
     // Return variables
     XrResult xr_result;

     //Would do this if we were getting the number
     //But this should already be defined from previous functions
     uint32_t real_view_count;
     xr_result = xrEnumerateViewConfigurationViews(*xr_instance_ptr, *xr_system_id, xr_vct, 0, &real_view_count, NULL);

     if (real_view_count != xr_vcv_set_ptr->view_count){
	  fprintf(stderr, "Error: Number of views xr_vcv_set %d does not match actual amount of views %d!\n",
		  xr_vcv_set_ptr->view_count, real_view_count);
	  return 2;
     }

     xr_result = xrEnumerateViewConfigurationViews(*xr_instance_ptr, *xr_system_id, xr_vct,
						   xr_vcv_set_ptr->view_count, &(xr_vcv_set_ptr->view_count),
						   xr_vcv_set_ptr->vcv);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get view configuration views");
	  return 1;
     }
}

struct imgsize{
     uint32_t width;
     uint32_t height;
};

void set_imgsize_from_vcvs(struct xr_vcv_set* xr_vcv_set, struct imgsize *imgsize){
     imgsize->width = 0;
     imgsize->height = 0;
     for (int i=0; i<xr_vcv_set->view_count; i++){
	  fprintf(stdout, "Recommended image width of vcv %d: %d\n", i,
		  xr_vcv_set->vcv[i].recommendedImageRectWidth);
	  fprintf(stdout, "Recommended image height of vcv %d: %d\n", i,
		  xr_vcv_set->vcv[i].recommendedImageRectHeight);
	  // The weird operator we use is explained here:
	  // https://publications.gbdirect.co.uk//c_book/chapter3/strange_operators.html
	  imgsize->width = (xr_vcv_set->vcv[i].recommendedImageRectWidth > imgsize->width) ?
	       xr_vcv_set->vcv[i].recommendedImageRectWidth : imgsize->width;
	  imgsize->height = (xr_vcv_set->vcv[i].recommendedImageRectHeight > imgsize->height) ?
	       xr_vcv_set->vcv[i].recommendedImageRectHeight : imgsize->height;
     }
     fprintf(stdout, "Using image size %dx%d", imgsize->width, imgsize->height);
}


struct xr_formats {
     uint32_t count;
     int64_t* formats;
};

void print_formats(struct xr_formats *formats){
     if (formats->count > 0){
	  int i;
	  for (i=0; i<(formats->count-1); i++){
	       fprintf(stdout, "%ld, ", formats->formats[i]);
	  }
	  fprintf(stdout, "%ld\n", formats->formats[i]);
     } else {
	  fprintf(stdout, "None\n");
     }
}

// string_VkFormat is apparently not meant to be used by other programs
// TODO: Make or find custom implementation of this
/*void print_formats_vk(struct xr_formats *formats){
     if (formats->count > 0){
	  int i;
	  for (i=0; i<(formats->count-1); i++){
	       fprintf(stdout, "%s, ", string_VkFormat(formats->formats[i]));
	  }
	  fprintf(stdout, "%s\n", string_VkFormat(formats->formats[i]));
     } else {
	  fprintf(stdout, "None\n");
     }
}*/

int select_openxr_format(struct xr_formats *available_formats, struct xr_formats *format_list, int64_t *return_format){
     fprintf(stdout, "Available formats: ");
     print_formats(available_formats);
     fprintf(stdout, "Requested formats: ");
     print_formats(format_list);
     
     for (int i=0; i<format_list->count; i++){
	  for (int j=0; j<available_formats->count; j++){
	       if (available_formats->formats[j] == format_list->formats[i]){
		    fprintf(stdout, "Choosing format: %ld\n", available_formats->formats[j]);
		    *return_format = available_formats->formats[j];
		    return 0;
	       }
	  }
     }

     fprintf(stderr, "Error: No requested formats are available\n");
     return 1;
}

/*int select_openxr_format_vk(struct xr_formats *available_formats, struct xr_formats *format_list, int64_t *return_format){
     fprintf(stdout, "Available formats: ");
     print_formats_vk(available_formats);
     fprintf(stdout, "Requested formats: ");
     print_formats_vk(format_list);
     
     for (int i=0; i<format_list->count; i++){
	  for (int j=0; j<available_formats->count; j++){
	       if (available_formats->formats[j] == format_list->formats[i]){
		    fprintf(stdout, "Choosing format: %s\n", string_VkFormat(available_formats->formats[j]));
		    *return_format = available_formats->formats[j];
		    return 0;
	       }
	  }
     }

     fprintf(stderr, "Error: No requested formats are available\n");
     return 1;
}*/

int check_openxr_format(struct xr_formats *available_formats, int64_t check_format){
     for (int i=0; i<available_formats->count; i++){
	  if (available_formats->formats[i] == check_format){
	       return 0;
	  }
     }
     fprintf(stderr, "Requested format %ld is not available!\n", check_format);
     return 1;
}


int init_openxr_vk_swapchain_static(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id, XrSession *xr_session_ptr,
				    XrSwapchain *xr_swapchain_ptr){
     
     // Return variables
     XrResult xr_result;

     //Get views... here, I think?
     //We will have to add more variables as input, unfortunately, but I see no other function that gets width
     XrViewConfigurationType xr_system_vct;
     if (get_openxr_view_configuration_type(xr_instance_ptr, xr_system_id,
					    &xr_system_vct)){
	  fprintf(stderr, "Could not initialise OpenXR swapchain due to error in getting OpenXR view configuration type\n");
	  return 1;
     }
     struct xr_vcv_set xr_vcvs;
     if (get_openxr_view_configuration_views(xr_instance_ptr,xr_system_id, xr_system_vct,
					     &xr_vcvs)){
	  fprintf(stderr, "Could not initialise OpenXR swapchain due to error in getting OpenXR view configuration views\n");
	  return 1;
     }
     //And then we can get the size of our image needed
     struct imgsize imgsize;
     set_imgsize_from_vcvs(&xr_vcvs, &imgsize);

     // Get formats
     // Inside this function instead of seperate to allocate array in right capacity without using heap
     struct xr_formats available_formats;
     xrEnumerateSwapchainFormats(*xr_session_ptr, 0, &(available_formats.count), NULL);
     int64_t format_arr[available_formats.count];
     available_formats.formats = format_arr;
     xrEnumerateSwapchainFormats(*xr_session_ptr, available_formats.count, &(available_formats.count),
				  available_formats.formats);
     // Run function to select format
     // For testing purposes no alpha channel for now, and only one format possible.
     int64_t needed_format = VK_FORMAT_R8G8B8_SRGB;
     struct xr_formats request_formats = {
	  .count = 1,
	  .formats = &needed_format
     };
     int64_t selected_format;
     if (select_openxr_format(&available_formats, &request_formats, &selected_format)){
	  fprintf(stderr, "Could not initialise OpenXR swapchain due to error in requesting format\n");
	  return 1;
     }

     struct XrSwapchainCreateInfo xr_swapchain_create_info = {
	  .type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
	  .next = NULL,
	  // We are only rendering a static test pattern for now, hence the name of the program
	  // This will be changed when this project is used as a basis for future improvement
	  .createFlags = XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT,
	  .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
	  .format = selected_format,
	  //Not sure what this should be, so using 1 for now
	  .sampleCount = 1,
	  .width = imgsize.width,
	  .height = imgsize.height,
	  .faceCount = 1,
	  .arraySize = xr_vcvs.view_count,
	  .mipCount = 1
     };

     xr_result = xrCreateSwapchain(*xr_session_ptr, &xr_swapchain_create_info, xr_swapchain_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "initialise OpenXR swapchain");
	  return 1;
     }

     return 0;
}

int destroy_openxr_swapchain(XrSwapchain *xr_swapchain_ptr){
     
     // Return variables
     XrResult xr_result;

     xr_result = xrDestroySwapchain(*xr_swapchain_ptr);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "close OpenXR swapchain");
	  return 1;
     }

     return 0;
}

int submit_colour_pattern_xr_vk(XrSession *xr_session_ptr, XrSwapchain *xr_swapchain_ptr, XrViewConfigurationType xr_vct){
     
     // Return variables
     XrResult xr_result;

     //TODO: Generate this with xrEnumerateViewConfigurationViews()
     //uint32_t view_configuration_num_displays = 2;
     //Or we could just use the one from xrLocateViews?

     //Find when our frame should be rendered
     struct XrFrameWaitInfo xr_frame_wait_info = {
	  .type = XR_TYPE_FRAME_WAIT_INFO,
	  .next = NULL
     };

     struct XrFrameState xr_frame_state = {
	  .type = XR_TYPE_FRAME_STATE
     };

     xr_result = xrWaitFrame(*xr_session_ptr, &xr_frame_wait_info, &xr_frame_state);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get OpenXR frame state");
	  return 1;
     }

     XrFrameBeginInfo xr_frame_begin_info = {
	  .type = XR_TYPE_FRAME_BEGIN_INFO,
	  .next = NULL
     };

     xr_result = xrBeginFrame(*xr_session_ptr, &xr_frame_begin_info);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "begin OpenXR frame");
	  return 1;
     }

     //Get reference space to pass to projection layer struct
     XrSpace reference_space_view;
     struct XrReferenceSpaceCreateInfo reference_space_create_info_view = {
	  .type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
	  .next = NULL,
	  .referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW,
	  .poseInReferenceSpace = {
	       .orientation = {
		    .x = 0,
		    .y = 0,
		    .z = 0,
		    .w = 1
	       },
	       .position = {
		    .x = 0,
		    .y = 0,
		    .z = 0
	       }
	  }
     };
     xr_result = xrCreateReferenceSpace(*xr_session_ptr, &reference_space_create_info_view, &reference_space_view);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get reference space");
	  return 1;
     }

     // Get view number, and views for FOV (and later, to know where to render things from)
     XrViewLocateInfo xr_view_locate_info = {
	  .type = XR_TYPE_VIEW_LOCATE_INFO,
	  .next = NULL,
	  //TODO: Link with other code
	  .viewConfigurationType = xr_vct,
	  .displayTime = xr_frame_state.predictedDisplayTime,
	  .space = reference_space_view
     };
     XrViewState xr_view_state;
     uint32_t xr_view_count;
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       0, &xr_view_count, NULL);
     XrView xr_views[xr_view_count];
     uint32_t xr_located_view_count;
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       xr_view_count, &xr_located_view_count, xr_views);

     //TODO: Change this
     //Just putting this so everything compiles; the function isn't done yet
     uint32_t num_displays = xr_located_view_count;
     
     XrCompositionLayerBaseHeader *layers[num_displays];
     XrCompositionLayerProjection projection_layers[num_displays];
     for (int i=0; i<num_displays; i++){
	  projection_layers[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
	  projection_layers[i].next = NULL;
	  projection_layers[i].layerFlags = 0;
	  projection_layers[i].space = reference_space_view;
	  projection_layers[i].viewCount = num_displays;
	  XrCompositionLayerProjectionView projection_views[xr_view_count];
	  for (int j=0; j<xr_view_count; j++){
	       projection_views[j].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
	       projection_views[j].next = NULL;
	       projection_views[j].pose = xr_views[j].pose;
	       projection_views[j].fov = xr_views[j].fov;
	       //projection_views[j].subImage = NULL;
	  };
	  projection_layers[i].views = projection_views;

	  //Needs cast. Is this ideal, or should I just make the other variable XrCompositionLayerProjection in the first place?
	  layers[i] = (XrCompositionLayerBaseHeader *)&projection_layers[i];
     }
	  

     XrFrameEndInfo xr_frame_end_info = {
	  .type = XR_TYPE_FRAME_END_INFO,
	  .next = NULL,
	  .displayTime = xr_frame_state.predictedDisplayTime,//XR frame state tells us when to render it
	  .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
	  .layerCount = num_displays
	  //.layers = &layers //Don't know how to get these yet
     };

     xr_result = xrEndFrame(*xr_session_ptr, &xr_frame_end_info);
}

struct openxr_prepare {
     XrInstance *xr_instance;
     XrSystemId xr_system_id;
};

int main (int argc, char **argv) {
     // Timing
     // How fast does each function take?
     start_time_get_failed = clock_gettime(CLOCK_MONOTONIC, &start_time);
     if (start_time_get_failed){
	  perror("clock_gettime failed");
     }
     struct timespec new_time;
     uint64_t time_ellapsed_ms;
     
     //Set global program name
     global_program_name = PROGRAM_NAME;
     //global_program_version = PROGRAM_VERSION;
     //global_engine_name = ENGINE_NAME;
     //global_engine_version = ENGINE_VERSION;

     // We use our device layers twice
     // In case we encounter an older Vulkan version that has seperate instance and device layers
     const char* validation_layer_name = "VK_LAYER_KHRONOS_validation";
     struct vk_layers vk_layers = {
	  .enabledLayerCount = 1,
	  .ppEnabledLayerNames = &validation_layer_name
     };
     
     //Initialise OpenXR
     //Quotes from https://www.khronos.org/registry/OpenXR/specs/1.0/html/xrspec.html#_the_programmers_view_of_openxr
     //"A typical OpenXR program begins with a call to create an instance which establishes a connection to a runtime. "
     XrInstance xr_instance = XR_NULL_HANDLE;
     if(init_openxr_instance(&xr_instance)){
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR instance created successfully");
     }
     
     //"Then a call is made to create a system which selects for use a physical display and a subset of input, tracking, and graphics devices. "
     fprintf(stderr, "Creating system info... \n");
     XrSystemId xr_system_id;
     if(get_openxr_system_id(&xr_instance, &xr_system_id)){
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Created system info");
     }

     // Initialise Vulkan
     VkInstance vk_instance;
     fprintf(stderr, "Initialising Vulkan instance... \n");
     if (init_vulkan_instance_fromxr(&xr_instance, &xr_system_id, &vk_layers, &vk_instance)){
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Vulkan instance created successfully");
     }

     //Initialise Vulkan devices
     VkPhysicalDevice vk_phys_device;
     if (get_vulkan_phys_device(&xr_instance, &xr_system_id, &vk_instance,  &vk_phys_device)){
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Vulkan physical device selected");
     }

     VkDevice vk_device;
     struct vk_queue_index_list vk_queue_index_list;
     if (create_vulkan_device(&xr_instance, &xr_system_id,
			      &vk_instance,  &vk_phys_device,
			      &vk_layers, &vk_device, &vk_queue_index_list)){
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Vulkan device created");
     }
     
     
     //"Subsequently a call is made to create buffers into which the application will render one or more views using the appropriate graphics APIs for the platform. "
     //create_openxr_buffers();
     // Except... uh... the swapchains need to be created AFTER the session is made, since they require a session to create them. I think this introduction must be out of order


     //Get view configuration type
     XrViewConfigurationType xr_vct;
     if (get_openxr_view_configuration_type(&xr_instance, &xr_system_id, &xr_vct)){
	  fprintf(stderr, "Could not get OpenXR view configuration type.\n");
	  fprintf(stderr, "Falling back to XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO (%d)", XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
	  xr_vct = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
     } else {
	  time_message("OpenXR view configuration type set");
     }
     
     //"Finally calls are made to create a session and begin the application’s XR rendering loop."
     XrSession xr_session;
     if(initialise_openxr_vk_session(&xr_instance, &xr_system_id,
				  &vk_instance, &vk_phys_device,
				  &vk_device, &vk_queue_index_list,
				  &xr_session)){
	  destroy_vulkan_device(&vk_device, &vk_queue_index_list);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR session created");
     }

     if(begin_openxr_session(&xr_session, xr_vct)){
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_device(&vk_device, &vk_queue_index_list);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR session initiated");
     }

     XrSwapchain xr_swapchain;
     if(init_openxr_vk_swapchain_static(&xr_instance, &xr_system_id, &xr_session,
					&xr_swapchain)){
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_device(&vk_device, &vk_queue_index_list);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Initialised OpenXR swapchain");
     }

     
     //while (running) {
	  //Process events. 
	  
     //}

     // Clean up
     destroy_openxr_swapchain(&xr_swapchain);
     close_openxr_session(&xr_session);
     destroy_openxr_session(&xr_session);
     destroy_vulkan_device(&vk_device, &vk_queue_index_list);
     destroy_vulkan_instance(&vk_instance);
     destroy_openxr_instance(&xr_instance);
}
