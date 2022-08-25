#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
//Wow, can't believe I didn't have this defined already
//Using this for a test to see if I set the clear value to not-zero
#include <limits.h>
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#define XR_USE_TIMESPEC
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_reflection.h>
#include "xr_linear.h"
#define PROGRAM_VERSION 0;
#define PROGRAM_NAME "OpenXR Test Pattern"
#define ENGINE_NAME "\0"
#define ENGINE_VERSION 0

#define BROKEN_OPENXR_VERSION_COMPAT

static char *global_program_name;
//static int global_program_version;
//static char *global_engine_name;
//static int global_engine_version;

int looping = 0;

//Note: This structure and function will only work properly when waiting threads are created and re-launched from the same thread.
//This is designed to be used from our main thread to launch multiple threads waiting for the same variables to be initialised
typedef struct wait_threads {
     uint32_t count;
     pthread_t *threads;
} wait_threads;
int resume_wait_threads(wait_threads* wait_threads_ptr){
     int pthread_kill_return = 0;
     for (uint32_t i=0; i<wait_threads_ptr->count; i++){
	  //pthread_kill_return = pthread_kill(wait_threads_ptr->threads[i], SIGCONT);
	  pthread_kill_return = pthread_kill(wait_threads_ptr->threads[i], SIGUSR1);
	  if (pthread_kill_return){
	       fprintf(stderr, "Error: Could not resume wait_thread %d due to error %d.\n", i, pthread_kill_return);
	  }
     }
     return 0;
}

void wake_handler(int sig){
     fprintf(stderr, "Thread restarted\n");
}

//Global timing so we can get our run time in other functions and threads
struct timespec start_time;
int start_time_get_failed;

void time_message(const char *message, ...){
     va_list ap;
     va_start(ap, message);
     vfprintf(stderr, message, ap);
     va_end(ap);
     if (!start_time_get_failed){
	  struct timespec my_time;
	  if (clock_gettime(CLOCK_MONOTONIC, &my_time)){
	       perror("clock_gettime failed");
	  } else {
	       uint64_t time_ellapsed_ms =
		    ((uint64_t)((my_time.tv_sec*1000)+(my_time.tv_nsec/1e6)))-
		    ((uint64_t)((start_time.tv_sec*1000)+(start_time.tv_nsec/1e6)));
	       fprintf(stderr, " at %lums. \n", time_ellapsed_ms);
	       return;
	  }
     }
     fprintf(stderr, ". \n");
}

struct time_wrapper {
     struct timespec time;
     char time_get_failed;
};

void init_time_wrapper(struct time_wrapper *time_wrapper){
     if (clock_gettime(CLOCK_MONOTONIC, &(time_wrapper->time))){
	  time_wrapper->time_get_failed = 1;
	  perror("clock_gettime failed");
     }
}

void frame_time_message(struct time_wrapper *frame_time, const char *message, ...){
     va_list ap;
     va_start(ap, message);
     vfprintf(stderr, message, ap);
     va_end(ap);
     if (!frame_time->time_get_failed){
	  struct timespec current_time;
	  if (clock_gettime(CLOCK_MONOTONIC, &current_time)){
	       frame_time->time_get_failed = 1;
	       perror("clock_gettime failed");
	  } else {
	       uint64_t time_ellapsed_ms =
		    ((uint64_t)((current_time.tv_sec*1000)+(current_time.tv_nsec/1e6)))-
		    ((uint64_t)((frame_time->time.tv_sec*1000)+(frame_time->time.tv_nsec/1e6)));
	       frame_time->time = current_time;
	       fprintf(stderr, " after %lums. \n", time_ellapsed_ms);
	       return;
	  }
     }
     fprintf(stderr, ". \n");
}

void frame_time_message_from(struct time_wrapper *frame_time, const char *message, const char *from, ...){
     va_list ap;
     va_start(ap, from);
     vfprintf(stderr, message, ap);
     va_end(ap);
     if (!frame_time->time_get_failed){
	  struct timespec current_time;
	  if (clock_gettime(CLOCK_MONOTONIC, &current_time)){
	       frame_time->time_get_failed = 1;
	       perror("clock_gettime failed");
	  } else {
	       uint64_t time_ellapsed_ms =
		    ((uint64_t)((current_time.tv_sec*1000)+(current_time.tv_nsec/1e6)))-
		    ((uint64_t)((frame_time->time.tv_sec*1000)+(frame_time->time.tv_nsec/1e6)));
	       frame_time->time = current_time;
	       fprintf(stderr, " after %lums from %s. \n", time_ellapsed_ms, from);
	       return;
	  }
     }
     fprintf(stderr, ". \n");
}

void error_openxr_message(XrResult error, const char *message, ...){
     va_list ap;
     va_start(ap, message);
     fprintf(stderr, "Failed to ");
     vfprintf(stderr, message, ap);
     fprintf(stderr, " due to OpenXR error %d\n", error);
     va_end(ap);
}

void error_vulkan_message(VkResult error, const char *message, ...){
     va_list ap;
     va_start(ap, message);
     fprintf(stderr, "Failed to ");
     vfprintf(stderr, message, ap);
     fprintf(stderr, " due to Vulkan error %d\n", error);
     va_end(ap);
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
     //Enable XR_KHR_convert_timespec_time
     const char* convert_timespec_time_extension_name = "XR_KHR_convert_timespec_time";
     //Array extension names
     const char* extension_names[] = {graphics_api_extension_name, convert_timespec_time_extension_name};
     //Link to create_info
     create_info.enabledExtensionNames = extension_names;
     create_info.enabledExtensionCount = 2;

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

struct vk_layers {
     uint32_t enabledLayerCount;
     const char* const* ppEnabledLayerNames;
};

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
     application_info.pEngineName = "\0";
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
     //Just in case this fixes our uninitialised value error
     const char *dummyextensionname = "\0";
     vk_create_info.ppEnabledExtensionNames = &dummyextensionname;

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
     return 0;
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

typedef struct vk_queue_list {
     int count;
     uint32_t graphics_queue_index;
     uint32_t* queueFamilyIndex;
     uint32_t* queueIndex;
     VkFence* queue_fence;
     VkQueue* queue;
} vk_queue_list;

typedef struct vk_command_pool_wrapper {
     VkCommandPool cmd_pool;
     uint32_t cmd_buf_count;
     VkCommandBuffer* cmd_buf;
} vk_command_pool_wrapper;

typedef struct vk_device_wrapper {
     //Required for some functions that get properties, it is easier to include this in the wrapper to pass it to everything
     VkPhysicalDevice phys_device;
     VkDevice vk_device;
     //Mutexes and thread locks seem overly complicated just to see if vk_device is initialised
     //From what I understand, it is fine if all the threads that need vk_device execute at the same time, while when I look up the need for a mutex over a boolean, it seems that the problem only occurs if multiple programs might re-lock it.
     //But we are not re-locking it. Once it is open, it stays open until the program finishes.
     //Hopefully we are not making a silly mistake here. 
     uint8_t vk_device_initialised;
     //TODO: Make this not so messy
     uint32_t vk_pipeline_count;
     VkPipeline* vk_pipelines;
     //Is this even set to automatically deallocate?
     vk_queue_list vk_queue_list;
     //We need to know the VkDevice to free these
     uint32_t vk_command_pool_wrapper_count;
     vk_command_pool_wrapper* cmd_pool_wrapper;
} vk_device_wrapper;

int init_unsignalled_fence(vk_device_wrapper* vk_wdevice, VkFence* fence){
     // Return variables
     VkResult vk_result;
     
     VkFenceCreateInfo unsignaled_fence_createinfo = {
	  .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0
     };
     vk_result = vkCreateFence(vk_wdevice->vk_device, &unsignaled_fence_createinfo, NULL, fence);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "create Vulkan fence");
	  return 1;
     }

     return 0;
}

void free_fence(vk_device_wrapper* vk_wdevice, VkFence* fence){
     vkDestroyFence(vk_wdevice->vk_device, *fence, NULL);
}

int create_vulkan_device(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id,
			 VkInstance *vk_instance_ptr,  VkPhysicalDevice *vk_phys_device_ptr,
			 struct vk_layers *vk_layers_ptr,
			 wait_threads* device_wait_threads,
			 vk_device_wrapper *vk_device_wrapper_ptr){

     // Return variables
     XrResult xr_result;
     VkResult vk_result;

     vk_device_wrapper_ptr->phys_device = *vk_phys_device_ptr;
     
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
     for (uint32_t i=0; i<vk_queue_create_info.queueCount; i++){
	  queue_priorities[i] = 7/8;
     }
     //Get queue families available
     uint32_t queue_family_property_count;
     vkGetPhysicalDeviceQueueFamilyProperties(*vk_phys_device_ptr, &queue_family_property_count, NULL);
     time_message("Physical queue property count retrieved");
     VkQueueFamilyProperties queue_family_properties[queue_family_property_count];
     vkGetPhysicalDeviceQueueFamilyProperties(*vk_phys_device_ptr, &queue_family_property_count, queue_family_properties);
     time_message("Physical queue properties retrieved");
     //For debuggins, list all the queue flags
     for (uint32_t i=0; i<queue_family_property_count; i++){
	  fprintf(stderr, "Queue family %u properties, value %u: \n", i, queue_family_properties[i].queueFlags);
	  fprintf(stderr, "VK_QUEUE_GRAPHICS_BIT: %d\n", queue_family_properties[i].queueFlags&VK_QUEUE_GRAPHICS_BIT);
	  fprintf(stderr, "VK_QUEUE_COMPUTE_BIT: %d\n", queue_family_properties[i].queueFlags&VK_QUEUE_COMPUTE_BIT);
	  fprintf(stderr, "VK_QUEUE_TRANSFER_BIT: %d\n", queue_family_properties[i].queueFlags&VK_QUEUE_TRANSFER_BIT);
	  fprintf(stderr, "VK_QUEUE_SPARSE_BINDING_BIT: %d\n", queue_family_properties[i].queueFlags&VK_QUEUE_SPARSE_BINDING_BIT);
     }
     //Find which queue family we should use and set it
     for (uint32_t i=0; i<queue_family_property_count; i++){
	  if(queue_family_properties[i].queueFlags&VK_QUEUE_GRAPHICS_BIT){
	       vk_queue_create_info.queueFamilyIndex = i;
	       fprintf(stderr, "Queue family index: %d\n", i);
	       break;
	  }
     }

     

     //For multiview
     //TODO: Fallback if multiview is not supported?
     struct VkPhysicalDeviceFeatures enabled_vk_physical_device_features = {0};
     enabled_vk_physical_device_features.multiViewport = VK_TRUE;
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
	  .pEnabledFeatures = &enabled_vk_physical_device_features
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
     xr_result = xrCreateVulkanDeviceKHR(*xr_instance_ptr, &xr_vk_device_create_info,
					 &(vk_device_wrapper_ptr->vk_device),
					 &vk_result);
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

     //Our vk_device itself is initialised
     vk_device_wrapper_ptr->vk_device_initialised = 1;
     //Restart all threads waiting on it
     resume_wait_threads(device_wait_threads);

     // Return queue indexes and retrieve queues
     vk_device_wrapper_ptr->vk_queue_list.count = vk_queue_create_info.queueCount;
     vk_device_wrapper_ptr->vk_queue_list.graphics_queue_index = 0;
     vk_device_wrapper_ptr->vk_queue_list.queueFamilyIndex =
	  malloc(sizeof(uint32_t)*vk_device_wrapper_ptr->vk_queue_list.count);
     vk_device_wrapper_ptr->vk_queue_list.queueIndex =
	  malloc(sizeof(uint32_t)*vk_device_wrapper_ptr->vk_queue_list.count);
     vk_device_wrapper_ptr->vk_queue_list.queue =
	  malloc(sizeof(VkQueue)*vk_device_wrapper_ptr->vk_queue_list.count);
     vk_device_wrapper_ptr->vk_queue_list.queue_fence =
	  malloc(sizeof(VkFence)*vk_device_wrapper_ptr->vk_queue_list.count);
     for (uint32_t i=0; i<vk_device_wrapper_ptr->vk_queue_list.count; i++){
	  vk_device_wrapper_ptr->vk_queue_list.queueFamilyIndex[i] = vk_queue_create_info.queueFamilyIndex;
	  vk_device_wrapper_ptr->vk_queue_list.queueIndex[i] = i;
	  init_unsignalled_fence(vk_device_wrapper_ptr, &vk_device_wrapper_ptr->vk_queue_list.queue_fence[i]);
	  
	  vkGetDeviceQueue(vk_device_wrapper_ptr->vk_device,
			   vk_device_wrapper_ptr->vk_queue_list.queueFamilyIndex[i], i,
			   &(vk_device_wrapper_ptr->vk_queue_list.queue[i]));
     }

     // Return 0
     return 0;
}

void destroy_vk_pipelines(VkDevice* vk_device, uint32_t pipelines_count, VkPipeline* vk_pipelines){
     for (uint32_t i=0; i<pipelines_count; i++){
	  //TODO: Implement this NULL handle check in other places too
	  if (vk_pipelines[i] != VK_NULL_HANDLE){
	       vkDestroyPipeline(*vk_device, vk_pipelines[i], NULL);
	  }
     }
}

void destroy_wvk_pipelines(vk_device_wrapper* vk_wdevice){
     uint32_t pipelines_count = vk_wdevice->vk_pipeline_count;
     VkPipeline* vk_pipelines = vk_wdevice->vk_pipelines;
     for (uint32_t i=pipelines_count; i>0; i--){
	  fprintf(stderr, "Destroying pipeline %d...\n", i-1);
	  //TODO: Implement this NULL handle check in other places too
	  //TODO: Test stability of this if we run ctrl+c multiple times
	  if (vk_pipelines[i] != VK_NULL_HANDLE){
	       vkDestroyPipeline(vk_wdevice->vk_device, vk_pipelines[i-1], NULL);
	  }
	  vk_wdevice->vk_pipeline_count--;
     }
}

int destroy_vulkan_wdevice(vk_device_wrapper *vk_wdevice){
     fprintf(stderr, "Destroying Vulkan device... \n");
     vk_queue_list* vk_queue_list = &vk_wdevice->vk_queue_list;
     free(vk_queue_list->queueFamilyIndex);
     free(vk_queue_list->queueIndex);
     free(vk_queue_list->queue);
     //Free fences
     for (uint32_t i=0; i<vk_queue_list->count; i++){
	  free_fence(vk_wdevice, &vk_queue_list->queue_fence[i]);
     }
     free(vk_queue_list->queue_fence);
     destroy_wvk_pipelines(vk_wdevice);
     //Could potentially help make sure things are clean?
     //TODO: Check this
     vkDeviceWaitIdle(vk_wdevice->vk_device);
     vkDestroyDevice(vk_wdevice->vk_device, NULL);
     return 0;
}

int initialise_openxr_vk_session(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id_ptr,
				 VkInstance *vk_instance_ptr, VkPhysicalDevice *vk_phys_device_ptr,
				 vk_device_wrapper *vk_wdevice,
				 XrSession *xr_session_ptr){
     
     // Return variables
     XrResult xr_result;

     uint32_t graphics_queue_index = vk_wdevice->vk_queue_list.graphics_queue_index;

     //Debug
     fprintf(stderr, "Queue family index: %d\n",
	     vk_wdevice->vk_queue_list.queueFamilyIndex[graphics_queue_index]);
     
     struct XrGraphicsBindingVulkanKHR vk_graphics_binding = {
	  .type = XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR,
	  .next = NULL,
	  .instance = *vk_instance_ptr,
	  .physicalDevice = *vk_phys_device_ptr,
	  .device = vk_wdevice->vk_device,
	  .queueFamilyIndex = vk_wdevice->vk_queue_list.queueFamilyIndex[graphics_queue_index],
	  .queueIndex = vk_wdevice->vk_queue_list.queueIndex[graphics_queue_index]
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

typedef struct imgsize{
     uint32_t width;
     uint32_t height;
} imgsize;

typedef struct view_configuration_info {
     unsigned char initialised;
     XrViewConfigurationType xr_vct;
     uint32_t view_count;
     XrViewConfigurationView *vcvs;
     uint32_t image_count;
     imgsize* image_sizes;
     //PLACE 2 I AM WORKING
     unsigned char* use_multiview;
     uint32_t* image_layers;
} view_configuration_info;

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

     fprintf(stderr, "Ending OpenXR Session... \n");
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

     fprintf(stderr, "Requesting end of OpenXR session... \n");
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

     for (uint32_t i=0; i<view_configuration_count; i++){
	  fprintf(stdout, "View configuration available: %u\n", view_configuration_types[i]);
     }

     fprintf(stdout, "Using view configuration type %u\n", view_configuration_types[0]);
     *output_vct = view_configuration_types[0];
     return 0;
}

struct xr_vcv_set{
     uint32_t count;
     //VCV = View Configuration View. Too long to write so shortening it. 
     XrViewConfigurationView *vcvs;
};

void set_imgsize_from_vcvs(struct xr_vcv_set* xr_vcv_set, struct imgsize *imgsize){
     imgsize->width = 0;
     imgsize->height = 0;
     for (uint32_t i=0; i<xr_vcv_set->count; i++){
	  fprintf(stdout, "Recommended image width of vcv %d: %d\n", i,
		  xr_vcv_set->vcvs[i].recommendedImageRectWidth);
	  fprintf(stdout, "Recommended image height of vcv %d: %d\n", i,
		  xr_vcv_set->vcvs[i].recommendedImageRectHeight);
	  // The weird operator we use is explained here:
	  // https://publications.gbdirect.co.uk//c_book/chapter3/strange_operators.html
	  imgsize->width = (xr_vcv_set->vcvs[i].recommendedImageRectWidth > imgsize->width) ?
	       xr_vcv_set->vcvs[i].recommendedImageRectWidth : imgsize->width;
	  imgsize->height = (xr_vcv_set->vcvs[i].recommendedImageRectHeight > imgsize->height) ?
	       xr_vcv_set->vcvs[i].recommendedImageRectHeight : imgsize->height;
     }
     fprintf(stdout, "Using image size %dx%d\n", imgsize->width, imgsize->height);
}


struct xr_formats {
     uint32_t count;
     int64_t* formats;
};

void print_formats(struct xr_formats *formats){
     if (formats->count > 0){
	  uint32_t i;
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
	  uint32_t i;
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
     
     for (uint32_t i=0; i<format_list->count; i++){
	  for (uint32_t j=0; j<available_formats->count; j++){
	       if (available_formats->formats[j] == format_list->formats[i]){
		    fprintf(stdout, "Choosing format: %ld\n", available_formats->formats[j]);
		    //Remember: Only set this once it is finished. This variable is also used as a check for if it is set. 
		    *return_format = available_formats->formats[j];
		    return 0;
	       }
	  }
     }

     fprintf(stderr, "Error: No requested formats are available\n");
     return 1;
}

int predef_select_openxr_format(XrSession* xr_session_ptr, int64_t* selected_format){
     //Retrieve formats, a function shared between both swapchains
     // Inside this function instead of seperate to allocate array in right capacity without using heap
     struct xr_formats available_formats;
     xrEnumerateSwapchainFormats(*xr_session_ptr, 0, &(available_formats.count), NULL);
     int64_t format_arr[available_formats.count];
     available_formats.formats = format_arr;
     xrEnumerateSwapchainFormats(*xr_session_ptr, available_formats.count, &(available_formats.count),
				 available_formats.formats);
     // Run function to select format
     int64_t needed_format = VK_FORMAT_R8G8B8A8_SRGB;
     struct xr_formats request_formats = {
	  .count = 1,
	  .formats = &needed_format
     };
     if (select_openxr_format(&available_formats, &request_formats, selected_format)){
	  fprintf(stderr, "Could not find compatible image format\n");
	  return 1;
     }
     return 0;
}

/*int select_openxr_format_vk(struct xr_formats *available_formats, struct xr_formats *format_list, int64_t *return_format){
     fprintf(stdout, "Available formats: ");
     print_formats_vk(available_formats);
     fprintf(stdout, "Requested formats: ");
     print_formats_vk(format_list);
     
     for (uint32_t i=0; i<format_list->count; i++){
	  for (uint32_t j=0; j<available_formats->count; j++){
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
     for (uint32_t i=0; i<available_formats->count; i++){
	  if (available_formats->formats[i] == check_format){
	       return 0;
	  }
     }
     fprintf(stderr, "Requested format %ld is not available!\n", check_format);
     return 1;
}

//TODO: Merge this information with vc_info
typedef struct xr_swapchain_wrapper {
     uint32_t width;
     uint32_t height;
     uint32_t layers;
     unsigned char initialised;
     XrSwapchain swapchain_xr;
     //Attempt to use one framebuffer per swapchain image to fix flickering
     uint32_t swapchain_buf_count;
     VkFramebuffer* framebuffer_vk;
} xr_swapchain_wrapper;

typedef struct xr_swapchains_wrapper {
     uint32_t count;
     unsigned static_render :1;
     //previously known as static_rendered
     //But since if statements take more resources than just assigningn it
     //We will assign it whether we static_render or not
     unsigned rendered :1;
     unsigned :0;
     xr_swapchain_wrapper* swapchain;
} xr_swapchains_wrapper;

//TODO: Put img_format in view_configuration_info
int init_xr_vk_swapchains(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id, XrSession *xr_session_ptr,
			  vk_device_wrapper* vk_wdevice,
			  view_configuration_info* vc_info, int64_t img_format,
			  VkRenderPass* render_passes, XrSwapchainCreateFlags create_flags, 
			  xr_swapchains_wrapper *swapchains){
     
     // Return variables
     XrResult xr_result;
     VkResult vk_result;

     //Allocate structures to wrap our swapchain
     //We can do this on the heap because we have a destroy function that already needs to be ran
     //So we will do so, to simplify our code
     //TODO: Do it like this other places too
     //TODO: Check it works well
     uint32_t swapchain_count = swapchains->count = vc_info->image_count;
     swapchains->swapchain = malloc(sizeof(xr_swapchain_wrapper)*swapchains->count);
     if (swapchains->swapchain == NULL){
	  perror("Failed to allocate memory to wrap swapchains");
	  return 1;
     }
     time_message("Allocated swapchains wrapper");

     //Set static render info
     if (create_flags&XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT){
	  swapchains->static_render = 1;
     } else {
	  swapchains->static_render = 0;
     }
     swapchains->rendered = 0;

     //For each image, create a swapchain
     for (uint32_t i=0; i<swapchain_count; i++){
	  //Set the size of our image and number of layers
	  //TODO: Just use vc_info
	  swapchains->swapchain[i].width = vc_info->image_sizes[i].width;
	  swapchains->swapchain[i].height = vc_info->image_sizes[i].height;
	  swapchains->swapchain[i].layers = vc_info->image_layers[i];
	  fprintf(stderr, "Image layers for swapchain %u: %u\n", i, vc_info->image_layers[i]);

	  struct XrSwapchainCreateInfo xr_swapchain_create_info = {
	       .type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
	       .next = NULL,
	       .createFlags = create_flags,
	       //.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
	       //.usageFlags = XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
	       .usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT,
	       .format = img_format,
	       //Not sure what this should be, so using 1 for now
	       //The example uses som GetSupportedSwapchainSampleCount function. Look into that
	       .sampleCount = vc_info->vcvs[i].recommendedSwapchainSampleCount,
	       .width = swapchains->swapchain[i].width,
	       .height = swapchains->swapchain[i].height,
	       .faceCount = 1,
	       .arraySize = vc_info->image_layers[i],
	       .mipCount = 1
	  };

	  xr_result = xrCreateSwapchain(*xr_session_ptr, &xr_swapchain_create_info, &(swapchains->swapchain[i].swapchain_xr));

	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "initialise OpenXR swapchain %d", i);
	       return 2;
	  }
	  swapchains->swapchain[i].initialised = 1;
	  time_message("Initialised swapchain %d", i);

	  //Use swapchain to initialise VkImages
	  //Get indexes of swapchain images to acquire
	  uint32_t* swapchain_buf_count = &(swapchains->swapchain[i].swapchain_buf_count);
	  xr_result = xrEnumerateSwapchainImages(swapchains->swapchain[i].swapchain_xr, 0, swapchain_buf_count, NULL);
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "retrieve swapchain image number");
	  }
	  //Create swapchain_buf_count framebuffer_vks
	  swapchains->swapchain[i].framebuffer_vk = calloc(*swapchain_buf_count, sizeof(VkFramebuffer));
	  //Appears to be 1 swapchain image per multiview layer if static, 3 if not.
	  //So it is triple-buffered? 
	  fprintf(stderr, "Number of swapchain images in swapchain %u: %u\n", i, *swapchain_buf_count);
	  XrSwapchainImageVulkanKHR swapchain_imgs[*swapchain_buf_count];
	  //TODO: Spec says they should always be identical. Only do this once? 
	  xr_result = xrEnumerateSwapchainImages(swapchains->swapchain[i].swapchain_xr, *swapchain_buf_count, swapchain_buf_count, (XrSwapchainImageBaseHeader *)&swapchain_imgs);
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "enumerate swapchain images");
	  }

	  //Image views for each image
	  //It appears, that each framebuffer needs its own attachments, and there are 3 buffers per swapchain?
	  uint32_t attachment_count = vc_info->image_layers[i] * (*swapchain_buf_count);
	  fprintf(stderr, "Attachment count for swapchain %d: layer count %d multiplied by %d swapchain buffers = %d\n", i, vc_info->image_layers[i], *swapchain_buf_count, attachment_count);
	  VkImageView image_view_attachments[attachment_count];
	  VkImageViewCreateInfo image_view_createinfo = {
	       .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
	       .pNext = NULL,
	       .flags = 0,
	       .image = VK_NULL_HANDLE,
	       .viewType = VK_IMAGE_VIEW_TYPE_2D,
	       .format = img_format,
	       .components = {
		    .r = VK_COMPONENT_SWIZZLE_R,
		    .g = VK_COMPONENT_SWIZZLE_G,
		    .b = VK_COMPONENT_SWIZZLE_B,
		    .a = VK_COMPONENT_SWIZZLE_A
	       },
	       .subresourceRange = {
		    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
		    //There is one mipmap, right?
		    .baseMipLevel = 0,
		    .levelCount = 1,
		    .baseArrayLayer = 0,
		    .layerCount = vc_info->image_layers[i]
	       }
	  };
	  for (uint32_t j = 0; j<attachment_count; j++){
	       fprintf(stderr, "Creating attachment %d\n", j);
	       image_view_createinfo.image = swapchain_imgs[j].image;
	       vk_result = vkCreateImageView(vk_wdevice->vk_device, &image_view_createinfo, NULL, &image_view_attachments[j]);
	       if (vk_result<0){
		    error_vulkan_message(vk_result, "create Vulkan image view %d for swapchain %d", j, i);
		    return 1;
	       }
	  }

	  //Framebuffer for this swapchain
	  VkFramebufferCreateInfo framebuffer_createinfo = {
	       .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
	       .pNext = NULL,
	       .flags = 0,
	       .renderPass = render_passes[0],
	       //We only point to one attachment. Each attachment is for colour, depth, etc, not for entirely different frames like OpenXR appears to give us. 
	       .attachmentCount = 1,
	       .pAttachments = image_view_attachments,
	       .width = swapchains->swapchain[i].width,
	       .height = swapchains->swapchain[i].height,
	       .layers = vc_info->image_layers[i]//TODO: wait what?? Hmm, but... should I have 1 attachment, how?
	       //TODO: Figure out how to properly create attachments for multiview
	  };
	  for (uint32_t j = 0; j<*swapchain_buf_count; j++){
	       //TODO: Should I only have one swapchain buffer??
	       framebuffer_createinfo.pAttachments = &image_view_attachments[j];
	       fprintf(stderr, "Creating framebuffer %d for swapchain %d\n", j, i);
	       vk_result = vkCreateFramebuffer(vk_wdevice->vk_device, &framebuffer_createinfo, NULL, &swapchains->swapchain[i].framebuffer_vk[j]);
	       if (vk_result<0){
		    error_vulkan_message(vk_result, "create Vulkan framebuffer for swapchain %d", i);
		    return 1;
	       }
	  }
     }

     return 0;
}

int init_xr_vk_swapchains_static(XrInstance *xr_instance_ptr, XrSystemId *xr_system_id, XrSession *xr_session_ptr,
				 vk_device_wrapper* vk_wdevice,
				 view_configuration_info* vc_info, int64_t img_format,
				 VkRenderPass* render_passes, 
				 xr_swapchains_wrapper *swapchains){
     return init_xr_vk_swapchains(xr_instance_ptr, xr_system_id, xr_session_ptr,
				  vk_wdevice,
				  vc_info, img_format,
	       // We are only rendering a static test pattern for now, hence the name of the program
	       // This will be changed when this project is used as a basis for future improvement
				  render_passes, XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT, 
				  swapchains);
}

int destroy_openxr_swapchains(xr_swapchains_wrapper *swapchains){
     
     // Return variables
     XrResult xr_result;
     int exit_status = 0;

     //This will stop incrementing if we find an uninitialised swapchain
     //This is fine, since if a single swapchain wasn't initialised, none of the ones after it will be either
     //Test this in the future; edge conditions are very unlikely to be met so could be cause for bugs
     for (uint32_t i=0; i<swapchains->count && swapchains->swapchain[i].initialised; i++){
	  free(swapchains->swapchain[i].framebuffer_vk);
	  
	  fprintf(stderr, "Destroying OpenXR swapchain %d... \n", i);
	  xr_result = xrDestroySwapchain(swapchains->swapchain[i].swapchain_xr);
	  
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "close OpenXR swapchain");
	       exit_status = 1;
	  }
     }

     free(swapchains->swapchain);

     return exit_status;
}

int set_vk_memory_type(VkPhysicalDevice vk_phys_device, VkMemoryPropertyFlags needed_properties, uint32_t* memtype){
     VkPhysicalDeviceMemoryProperties vk_mem_properties;
     vkGetPhysicalDeviceMemoryProperties(vk_phys_device, &vk_mem_properties);
     for (int i=0; i<vk_mem_properties.memoryTypeCount; i++){
	  //Which heap we use isn't that important, since this is just a test function
	  //But if we use it later, we should probably pay attention to heapIndex
	  if ((vk_mem_properties.memoryTypes[i].propertyFlags & needed_properties) == needed_properties){
	       *memtype = i;
	       fprintf(stderr, "Using memory type index %u\n", i);
	       return 0;
	  }
     }
     fprintf(stderr, "Error: Memory type with required properties %u is not available\n", needed_properties);
     return 1;
}

int create_vk_command_pool(vk_device_wrapper* vk_wdevice, vk_command_pool_wrapper* vk_cmd_pool_wrap){

     //Return variables
     VkResult vk_result;

     VkCommandPoolCreateInfo vk_command_pool_create_info = {
	  .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
	  .pNext = NULL,
	  //TODO: Optimise to not have this bit on every buffer? 
	  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
	  .queueFamilyIndex = vk_wdevice->vk_queue_list.queueFamilyIndex[0]
     };
     vk_result = vkCreateCommandPool(vk_wdevice->vk_device, &vk_command_pool_create_info, NULL,
				     &(vk_cmd_pool_wrap->cmd_pool));
     if (vk_result<0){
	  error_vulkan_message(vk_result, "create Vulkan command buffer pool");
	  return 1;
     }
     return 0;
}

void destroy_vk_device_wrapper_command_pools(vk_device_wrapper *vk_wdevice){
     for (int i=0; i<vk_wdevice->vk_command_pool_wrapper_count; i++){
	  vkDestroyCommandPool(vk_wdevice->vk_device, vk_wdevice->cmd_pool_wrapper[i].cmd_pool, NULL);
	  //Command buffers are automatically freed upon destroying the pool, so there is no need to free them ourselves unless we use malloc or plan to no longer use a command buffer before we destroy its command pool
     }
}

void destroy_vk_command_pool(vk_device_wrapper* vk_wdevice, vk_command_pool_wrapper* vk_cmd_pool_wrap){
     vkDestroyCommandPool(vk_wdevice->vk_device, vk_cmd_pool_wrap->cmd_pool, NULL);
}

int allocate_vk_command_buffers_gpu(VkDevice vk_device, vk_command_pool_wrapper *cmd_pool_wrap,
				    uint32_t start_index, uint32_t level, uint32_t buf_count){

     //Return variables
     VkResult vk_result;
     
     VkCommandBufferAllocateInfo vk_cmdbuf_allocate_info = {
	  .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
	  .pNext = NULL,
	  .commandPool = cmd_pool_wrap->cmd_pool,
	  .level = level,
	  .commandBufferCount = buf_count
     };
     vk_result = vkAllocateCommandBuffers(vk_device, &vk_cmdbuf_allocate_info,
					  &(cmd_pool_wrap->cmd_buf[start_index]));
     if (vk_result<0){
	  error_vulkan_message(vk_result, "allocate Vulkan command buffers");
	  return 1;
     }
     return 0;
}

int init_primary_vk_command_buffer(VkCommandBufferUsageFlags flags, VkCommandBuffer cmd_buf){
     
     //Return variables
     VkResult vk_result;

     VkCommandBufferBeginInfo vk_cmd_buf_begin_info = {
	  .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
	  .pNext = NULL,
	  .flags = flags,
	  .pInheritanceInfo = NULL
     };
     vk_result = vkBeginCommandBuffer(cmd_buf, &vk_cmd_buf_begin_info);

     if (vk_result<0){
	  error_vulkan_message(vk_result, "begin Vulkan command buffer");
	  return 1;
     }
     return 0;
}

int submit_reuse_vk_command_buffer(vk_device_wrapper* vk_wdevice,
				   uint32_t queue_index, VkCommandBuffer cmd_buf){
     
     //Return variables
     VkResult vk_result;
     
     vk_result = vkEndCommandBuffer(cmd_buf);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "end Vulkan command buffer");
	  return 1;
     }

     VkSubmitInfo vk_submit_info = {
	  .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
	  .pNext = NULL,
	  //TODO: Figure out what a semaphore is
	  .waitSemaphoreCount = 0,
	  .pWaitSemaphores = NULL,
	  .pWaitDstStageMask = NULL,
	  .commandBufferCount = 1,
	  .pCommandBuffers = &cmd_buf,
	  .signalSemaphoreCount = 0,
	  .pSignalSemaphores = NULL
     };
     VkFence* fence = &vk_wdevice->vk_queue_list.queue_fence[queue_index];
     vk_result = vkQueueSubmit(vk_wdevice->vk_queue_list.queue[queue_index],
			       1, &vk_submit_info,
			       *fence);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "submit Vulkan queue");
	  return 1;
     }

     //Wait for fence to know when command buffer has finished successfully
     //This is the same aberration from error_vulkan_message as in submit_render
     //TODO: Maybe do the same thing where UINT64_MAX is in a variable? Didn't at first when copying but now I realise it is used twice, so, may as well. Or, set the other one to be the same as this one?
     if (vkWaitForFences(vk_wdevice->vk_device, 1, fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS){
	  fprintf(stderr, "Error: Frame rendering took too longer than maximum render time %lu\n", UINT64_MAX);
	  return 1;
     }
     time_message("Command queue submitted");

     vk_result = vkResetFences(vk_wdevice->vk_device, 1, fence);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "reset Vulkan fence for queue %u", queue_index);
     }

     vk_result = vkResetCommandBuffer(cmd_buf, VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "reset Vulkan command buffer");
	  return 1;
     }

     return 0;
}

typedef struct rgba32 {
     uint8_t r;
     uint8_t g;
     uint8_t b;
     uint8_t a;
} rgba32;

typedef struct framebuff_rgba32 {
     uint32_t width;
     uint32_t height;
     rgba32* px;
} framebuff_rgba32;

void render_colour_pattern_cpu(framebuff_rgba32* image){
     uint32_t x, y;
     uint32_t width = image->width;
     uint32_t height = image->width;
     for (y = 0; y<height; y++){
	  for (x = 0; x<width; x++){
	       image->px[height*width + width].r = (uint8_t)((x/(width-1))*255);
	       image->px[height*width + width].g = (uint8_t)((y/(height-1))*255);
	       image->px[height*width + width].b = 0.2*255;
	       image->px[height*width + width].a = 1*255;
	  }
     }
}

int render_colour_pattern_projection_cpu_vk(XrCompositionLayerProjectionView *projection_view_ptr,
					    vk_device_wrapper* vk_wdevice, VkCommandBuffer vk_cmd_buf,
					    XrSwapchainImageVulkanKHR *swapchain_img_ptr){
     //Return variables
     VkResult vk_result;

     
     //Create framebuffer to CPU render into
     //Create wrapper, define width and height
     framebuff_rgba32 colour_image = {
	  .width = projection_view_ptr->subImage.imageRect.extent.width,
	  .height = projection_view_ptr->subImage.imageRect.extent.height
     };

     //How large our buffer will need to be
     uint32_t buffsize = colour_image.width*colour_image.height*sizeof(rgba32);

     //Create buffer
     VkBufferCreateInfo vk_buffer_create_info = {
	  .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .size = buffsize,
	  .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	  //VK_SHARING_MODE_CONCURRENT result MAY in lower performance access to the buffer, so, since we do not need concurrent access at the moment, we will use the other supported mode, exclusive
	  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	  //If we have concurrent on, these variables will be used
	  //We don't, but let's set them to allow accessed by all the queue families anyway.
	  //NOTE: We currently only have one queue. If we add more, maybe change this. 
	  .queueFamilyIndexCount = vk_wdevice->vk_queue_list.count,
	  .pQueueFamilyIndices = vk_wdevice->vk_queue_list.queueFamilyIndex
     };

     VkBuffer colour_buffer;
     vk_result = vkCreateBuffer(vk_wdevice->vk_device, &vk_buffer_create_info, NULL, &colour_buffer);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "allocate image buffer");
	  return 1;
     }

     //Assign memory to buffer

     //Memory size requirements may differ from our buffer memory size
     VkMemoryRequirements vk_memory_requirements;
     vkGetBufferMemoryRequirements(vk_wdevice->vk_device, colour_buffer, &vk_memory_requirements);

     //Allocate memory to map
     VkMemoryAllocateInfo mem_allocate_info = {
	  .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
	  .pNext = NULL,
	  .allocationSize = buffsize,
	  //Set this in .memoryTypeIndex in set_vk_memory_type()
     };
     if (set_vk_memory_type(vk_wdevice->phys_device,
			    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			    &mem_allocate_info.memoryTypeIndex)){
	  fprintf(stderr, "Error: Could not set Vulkan memory type\n");
	  return 1;
     }
     VkDeviceMemory buffer_memory;
     vk_result = vkAllocateMemory(vk_wdevice->vk_device, &mem_allocate_info, NULL, &buffer_memory);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "allocate image memory");
	  return 1;
     }

     //Bind memory to buffer
     vk_result = vkBindBufferMemory(vk_wdevice->vk_device, colour_buffer, buffer_memory, 0);

     //Map memory so we can access it
     vk_result = vkMapMemory(vk_wdevice->vk_device, buffer_memory, 0, vk_memory_requirements.size, 0,
			     (void **)&colour_image.px);

     //Render our colour pattern
     render_colour_pattern_cpu(&colour_image);

     //Init command buffer
     init_primary_vk_command_buffer(VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT, vk_cmd_buf);

     //Add copying buffer to VkImage to command buffer
     VkBufferImageCopy regions_to_copy = {
	  .bufferOffset = 0,
	  .bufferRowLength = 0,
	  .bufferImageHeight = 0,
	  .imageSubresource = {
	       .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
	       .mipLevel = 0,
	       .baseArrayLayer = 0,
	       .layerCount = 1
	  },
	  .imageOffset = {
	       .x = 0,
	       .y = 0,
	       .z = 0
	  },
	  .imageExtent = {
	       .width = colour_image.width,
	       .height = colour_image.height,
	       .depth = 1
	  }
     };
     //Can I use VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL? Or was the image not created with VK_IMAGE_LAYOUT_TRANSFER_DST_BIT
     vkCmdCopyBufferToImage(vk_cmd_buf, colour_buffer, swapchain_img_ptr->image, VK_IMAGE_LAYOUT_GENERAL, 1, &regions_to_copy);

     //Submit command buffer
     submit_reuse_vk_command_buffer(vk_wdevice, vk_wdevice->vk_queue_list.graphics_queue_index, vk_cmd_buf);

     //Clean up
     vkUnmapMemory(vk_wdevice->vk_device, buffer_memory);

     vkFreeMemory(vk_wdevice->vk_device, buffer_memory, NULL);

     vkDestroyBuffer(vk_wdevice->vk_device, colour_buffer, NULL);
     
     return 0;
}

//Device buffermem
typedef struct buffermem {
     VkBuffer buffer;
     VkDeviceMemory memory;
} buffermem;

int init_buffermem(vk_device_wrapper* vk_wdevice,
		   VkBufferCreateInfo* vk_buffer_create_info, VkMemoryPropertyFlags needed_memory_properties,
		   buffermem* bufmem){
     
     //Return variables
     VkResult vk_result;

     vk_result = vkCreateBuffer(vk_wdevice->vk_device, vk_buffer_create_info, NULL, &(bufmem->buffer));
     if (vk_result<0){
	  error_vulkan_message(vk_result, "allocate image buffer");
	  return 1;
     }

     //Assign memory to buffer

     //Memory size requirements may differ from our buffer memory size
     VkMemoryRequirements vk_memory_requirements;
     vkGetBufferMemoryRequirements(vk_wdevice->vk_device, bufmem->buffer, &vk_memory_requirements);

     //Allocate memory to map
     VkMemoryAllocateInfo mem_allocate_info = {
	  .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
	  .pNext = NULL,
	  .allocationSize = vk_memory_requirements.size,
	  //Set this in .memoryTypeIndex in set_vk_memory_type()
     };
     if (set_vk_memory_type(vk_wdevice->phys_device,
			    needed_memory_properties,
			    &mem_allocate_info.memoryTypeIndex)){
	  fprintf(stderr, "Error: Could not set Vulkan memory type\n");
	  return 1;
     }
     vk_result = vkAllocateMemory(vk_wdevice->vk_device, &mem_allocate_info, NULL, &(bufmem->memory));
     if (vk_result<0){
	  error_vulkan_message(vk_result, "allocate image memory");
	  return 1;
     }

     //Bind memory to buffer
     vk_result = vkBindBufferMemory(vk_wdevice->vk_device, bufmem->buffer, bufmem->memory, 0);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "bind buffer memory");
	  return 1;
     }

     return 0;
}

void destroy_buffermem(vk_device_wrapper* vk_wdevice, buffermem* bufmem){
     //Free memory
     vkFreeMemory(vk_wdevice->vk_device, bufmem->memory, NULL);
     //Destroy buffer attached to it
     vkDestroyBuffer(vk_wdevice->vk_device, bufmem->buffer, NULL);
}

//Mapped buffermem
typedef struct buffermem_mapped {
     VkBuffer buffer;
     VkDeviceMemory memory;
     void* mapped;
} buffermem_mapped;

int init_buffermem_mapped(vk_device_wrapper* vk_wdevice,
			  VkBufferCreateInfo* vk_buffer_create_info, VkMemoryPropertyFlags needed_memory_properties,
			  buffermem_mapped* bufmem){
     
     //Return variables
     VkResult vk_result;

     //Initialise buffermem
     init_buffermem(vk_wdevice, vk_buffer_create_info, needed_memory_properties, (buffermem *) bufmem);

     //Map memory so we can access it
     vk_result = vkMapMemory(vk_wdevice->vk_device, bufmem->memory, 0, VK_WHOLE_SIZE, 0,
			     &(bufmem->mapped));
     if (vk_result<0){
	  error_vulkan_message(vk_result, "map buffer memory");
	  return 1;
     }

     return 0;
}

void destroy_buffermem_mapped(vk_device_wrapper* vk_wdevice, buffermem_mapped* bufmem) {
     //Unmap memory
     vkUnmapMemory(vk_wdevice->vk_device, bufmem->memory);
     //Free everything else
     destroy_buffermem(vk_wdevice, (buffermem *)bufmem);
}

typedef struct vec4 {
     float x;
     float y;
     float z;
     float w;
} vec4;

typedef struct buffermem_vec4 {
     VkBuffer buffer;
     VkDeviceMemory memory;
     vec4* vec4;
     //Can safely add on extra variables if this is being interpreted as buffermem
     //As long as it is not in an array
     uint32_t vec4_count;
} buffermem_vec4;

typedef struct buffermem_rgba32 {
     VkBuffer buffer;
     VkDeviceMemory memory;
     rgba32* vertcol;
     //Can safely add on extra variables if this is being interpreted as buffermem
     //As long as it is not in an array
     uint32_t vertcol_count;
} buffermem_rgba32;

typedef struct col_verts_mapped {
     //Vertices
     buffermem_vec4 verts;
     //Vertex colours
     buffermem_rgba32 cols;
} col_verts_mapped;

typedef struct col_verts_device {
     //Vertices
     buffermem verts;
     //Vertex colours
     buffermem cols;
} col_verts_device;

//It is really not ideal to have two different functions doing the exact same thing
//But it is not efficient to figure out how to elegantly define the type of col_verts at the moment
//As a pointer to a void? As a generic header struct that includes the type?
//But, we do not want whether it is host-visible to be both a property in VkMemoryPropertyFlags and our header.
//We could include that information in the col_verts wrapper, but that messes with the structure of the program, where arguments come first, and objects last
//So for now we will just have two, and
//TODO: Fix later
int init_col_verts_mapped(vk_device_wrapper* vk_wdevice,
			  VkMemoryPropertyFlags needed_memory_properties, uint32_t num_col_verts,
			  col_verts_mapped* col_verts){
     VkBufferCreateInfo vk_buffer_create_info = {
	  .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .size = num_col_verts*sizeof(vec4),
	  //First our vertex buffer
	  .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	  //VK_SHARING_MODE_CONCURRENT result MAY in lower performance access to the buffer, so, since we do not need concurrent access at the moment, we will use the other supported mode, exclusive
	  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	  //If we have concurrent on, these variables will be used
	  //We don't, but let's set them to allow accessed by all the queue families anyway.
	  //NOTE: We currently only have one queue. If we add more, maybe change this. 
	  .queueFamilyIndexCount = vk_wdevice->vk_queue_list.count,
	  .pQueueFamilyIndices = vk_wdevice->vk_queue_list.queueFamilyIndex
     };
     if (init_buffermem_mapped(vk_wdevice, &vk_buffer_create_info, needed_memory_properties,
			       (buffermem_mapped *)&col_verts->verts)){
	  fprintf(stderr, "Failed to initialise vertices\n");
	  return 1;
     }
     vk_buffer_create_info.size = num_col_verts*sizeof(rgba32);
     if (init_buffermem_mapped(vk_wdevice, &vk_buffer_create_info, needed_memory_properties,
			       (buffermem_mapped *)&col_verts->cols)){
	  fprintf(stderr, "Failed to initialise vertex colour\n");
	  return 1;
     }
	  
     return 0;
}
int init_col_verts_device(vk_device_wrapper* vk_wdevice,
			  VkMemoryPropertyFlags needed_memory_properties, uint32_t num_col_verts,
			  col_verts_device* col_verts){
     VkBufferCreateInfo vk_buffer_create_info = {
	  .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .size = num_col_verts*sizeof(vec4),
	  //First our vertex buffer
	  .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	  //VK_SHARING_MODE_CONCURRENT result MAY in lower performance access to the buffer, so, since we do not need concurrent access at the moment, we will use the other supported mode, exclusive
	  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	  //If we have concurrent on, these variables will be used
	  //We don't, but let's set them to allow accessed by all the queue families anyway.
	  //NOTE: We currently only have one queue. If we add more, maybe change this. 
	  .queueFamilyIndexCount = vk_wdevice->vk_queue_list.count,
	  .pQueueFamilyIndices = vk_wdevice->vk_queue_list.queueFamilyIndex
     };
     if (init_buffermem(vk_wdevice, &vk_buffer_create_info, needed_memory_properties,
			       &col_verts->verts)){
	  fprintf(stderr, "Failed to initialise vertices\n");
	  return 1;
     }
     vk_buffer_create_info.size = num_col_verts*sizeof(rgba32);
     if (init_buffermem(vk_wdevice, &vk_buffer_create_info, needed_memory_properties,
			       &col_verts->cols)){
	  fprintf(stderr, "Failed to initialise vertex colour\n");
	  return 1;
     }
	  
     return 0;
}

void free_col_verts_mapped(vk_device_wrapper* vk_wdevice, col_verts_mapped* col_verts){
     destroy_buffermem_mapped(vk_wdevice, (buffermem_mapped*) &col_verts->verts);
     destroy_buffermem_mapped(vk_wdevice, (buffermem_mapped*) &col_verts->cols);
}
void free_col_verts_device(vk_device_wrapper* vk_wdevice, col_verts_device* col_verts){
     destroy_buffermem(vk_wdevice, &col_verts->verts);
     destroy_buffermem(vk_wdevice, &col_verts->cols);
}

int create_coltriangle_mapped(vk_device_wrapper* vk_wdevice,
			      col_verts_mapped* coltriangle){

     if(init_col_verts_mapped(vk_wdevice, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 3,
			      coltriangle)){
	  return 1;
     }
     
     vec4* verts = coltriangle->verts.vec4;
     rgba32* vertcols = coltriangle->cols.vertcol;

     verts[0].x = -0.5;
     verts[0].y = 0.5;
     verts[0].z = 0;
     verts[0].w = 1;
     vertcols[0].r = 255;
     vertcols[0].g = 0;
     vertcols[0].b = 0;
     vertcols[0].a = 255;

     verts[1].x = 0;
     verts[1].y = -0.5;
     verts[1].z = 0;
     verts[1].w = 1;
     vertcols[1].r = 0;
     vertcols[1].g = 255;
     vertcols[1].b = 0;
     vertcols[1].a = 255;

     verts[2].x = 0.5;
     verts[2].y = 0.5;
     verts[2].z = 0;
     verts[2].w = 1;
     vertcols[2].r = 0;
     vertcols[2].g = 0;
     vertcols[2].b = 255;
     vertcols[2].a = 255;

     return 0;
}

int copy_col_verts_mapped_to_device(vk_device_wrapper* vk_wdevice, VkCommandBuffer vk_cmd_buf,
				    uint32_t num_col_verts,
				    col_verts_mapped* mapped_colverts,
				    col_verts_device* device_colverts){
     init_primary_vk_command_buffer(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, vk_cmd_buf);
     
     VkBufferCopy copyregion = {
	  .srcOffset = 0,
	  .dstOffset = 0
     };

     //TODO? Link size with rest of code so it is consistent if it changes? 
     copyregion.size = num_col_verts*sizeof(vec4);
     vkCmdCopyBuffer(vk_cmd_buf, mapped_colverts->verts.buffer, device_colverts->verts.buffer, 1, &copyregion);

     copyregion.size = num_col_verts*sizeof(rgba32);
     vkCmdCopyBuffer(vk_cmd_buf, mapped_colverts->cols.buffer, device_colverts->cols.buffer, 1, &copyregion);

     //Submit and reuse command buffer
     if (submit_reuse_vk_command_buffer(vk_wdevice, vk_wdevice->vk_queue_list.graphics_queue_index, vk_cmd_buf)){
	  return 1;
     }

     return 0;
}

int create_coltriangle(vk_device_wrapper* vk_wdevice, VkCommandBuffer vk_cmd_buf, col_verts_device* coltriangle){
     col_verts_mapped coltriangle_init;
     if (create_coltriangle_mapped(vk_wdevice, &coltriangle_init)){
	  return 1;
     }

     if (init_col_verts_device(vk_wdevice, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 3, coltriangle)){
	  free_col_verts_mapped(vk_wdevice, &coltriangle_init);
	  return 1;
     }

     if (copy_col_verts_mapped_to_device(vk_wdevice, vk_cmd_buf, 3, &coltriangle_init, coltriangle)){
	  free_col_verts_mapped(vk_wdevice, &coltriangle_init);
	  return 1;
     }

     free_col_verts_mapped(vk_wdevice, &coltriangle_init);

     return 0;
}

int get_reference_space_view(XrSession *xr_session_ptr, XrSpace *reference_space_view){

     //Return variables
     XrResult xr_result;

     //Get reference space to pass to projection layer struct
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
     xr_result = xrCreateReferenceSpace(*xr_session_ptr, &reference_space_create_info_view, reference_space_view);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get reference space");
	  return 1;
     }

     return 0;
}

int submit_colour_pattern_xr_vk(XrSession *xr_session_ptr,
				XrViewConfigurationType xr_vct, XrSpace *reference_space_view,
				struct time_wrapper *frame_time,
				vk_device_wrapper *vk_device_wrapper_ptr, VkCommandBuffer vk_cmd_buf,
				xr_swapchains_wrapper *swapchains){
     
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

     // Get view number, and views for FOV (and later, to know where to render things from)
     //TODO: Do we need to do this every time? xrCreateReferenceSpace fails when done too much, so maybe this is not supposed to be ran many times either
     XrViewLocateInfo xr_view_locate_info = {
	  .type = XR_TYPE_VIEW_LOCATE_INFO,
	  .next = NULL,
	  //TODO: Link with other code
	  .viewConfigurationType = xr_vct,
	  .displayTime = xr_frame_state.predictedDisplayTime,
	  .space = *reference_space_view
     };
     XrViewState xr_view_state = {
	  .type = XR_TYPE_VIEW_STATE
     };
     uint32_t xr_view_count;
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       0, &xr_view_count, NULL);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "retrieve OpenXR view count");
	  return 1;
     }
     XrView xr_views[xr_view_count];
     for (int i=0; i<xr_view_count; i++){
	  xr_views[i].type = XR_TYPE_VIEW;
     }
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       xr_view_count, &xr_view_count, xr_views);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "retrieve OpenXR views");
	  return 1;
     }
     
     //Make our projection views and render using them as input
     XrCompositionLayerProjectionView projection_views[xr_view_count];
     for (uint32_t i=0; i<xr_view_count; i++){
	  
	  //We'll wait until later to acquire it, since the next image 
	  projection_views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
	  projection_views[i].next = NULL;
	  projection_views[i].pose = xr_views[i].pose;
	  projection_views[i].fov = xr_views[i].fov;
	  projection_views[i].subImage.swapchain = swapchains->swapchain[i].swapchain_xr;
	  projection_views[i].subImage.imageRect.offset.x = 0;
	  projection_views[i].subImage.imageRect.offset.y = 0;
	  projection_views[i].subImage.imageRect.extent.width = swapchains->swapchain[i].width;
	  projection_views[i].subImage.imageRect.extent.height = swapchains->swapchain[i].height;
	  projection_views[i].subImage.imageArrayIndex = i;

	  //Get indexes of swapchain images to acquire
	  uint32_t swapchain_img_count;
	  xr_result = xrEnumerateSwapchainImages(swapchains->swapchain[i].swapchain_xr, 0, &swapchain_img_count, NULL);
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "retrieve swapchain image number");
	  }
	  //There is 1 swapchain image
	  //We do not need this print function anymore, so commenting out
	  //fprintf(stderr, "Swapchain image count: %d\n", swapchain_img_count);
	  XrSwapchainImageVulkanKHR swapchain_imgs[swapchain_img_count];
	  xr_result = xrEnumerateSwapchainImages(swapchains->swapchain[i].swapchain_xr, swapchain_img_count, &swapchain_img_count, (XrSwapchainImageBaseHeader *)&swapchain_imgs);
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "enumerate swapchain images");
	  }

	  //if ((!swapchains->swapchain[i].static_render)||(!swapchains->swapchain[i].static_rendered)){
	  if ((!swapchains->static_render)||(!swapchains->rendered)){
	       //Start getting swapchain images to render to
	       char acquire_swapchains_successful = 0;
	       uint32_t swapchain_index;
	       for (uint32_t j=0; j<swapchain_img_count; j++){
		    xr_result = xrAcquireSwapchainImage(swapchains->swapchain[i].swapchain_xr, NULL, &swapchain_index);
		    if (XR_FAILED(xr_result)){
			 if (xr_result == XR_ERROR_CALL_ORDER_INVALID){
			      fprintf(stderr, "XR_ERROR_CALL_ORDER_INVALID. We probably have a static image swapchain but have rendered to it more than once. We'll just ignore this and not bother rendering to it. ");
			      acquire_swapchains_successful = 1;
			 } else {
			      error_openxr_message(xr_result, "acquire swapchain image.");
			      return 1;
			 }
		    }
	       }
	       fprintf(stdout, "acquire_swapchain_successful: %d. xr_frame_state.shouldRender: %d. \n",
		       acquire_swapchains_successful, xr_frame_state.shouldRender);

	       //Wait for our image to be available before writing to it
	       struct XrSwapchainImageWaitInfo swapchain_wait_info = {
		    .type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
		    .next = NULL,
		    .timeout = XR_INFINITE_DURATION
	       };
	       time_message("Waiting for swapchain image");
	       xr_result = xrWaitSwapchainImage(swapchains->swapchain[i].swapchain_xr, &swapchain_wait_info);
	       if (XR_FAILED(xr_result)){
		    error_openxr_message(xr_result, "run xrWairSwapchainImage");
	       }
	       time_message("Finished waiting for swapchain image");

	       //Do graphics work for this view
	       /*render_colour_pattern_projection_cpu_vk(&projection_views[i], vk_device_wrapper_ptr, vk_cmd_buf,
		 &swapchain_imgs[i]);*/

	       //Release image
	       xrReleaseSwapchainImage(swapchains->swapchain[i].swapchain_xr, NULL);

	       swapchains->rendered = 1;
	  }
     }
     //Make our projection layer
     //Put in an array in case we want more sometime later
     uint32_t projection_layer_count = 1;
     XrCompositionLayerProjection projection_layers[projection_layer_count];
     projection_layers[0].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
     projection_layers[0].next = NULL;
     projection_layers[0].layerFlags = XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
     //TODO Note: Another use of the reference space is actually here
     projection_layers[0].space = *reference_space_view;
     projection_layers[0].viewCount = xr_view_count;
     projection_layers[0].views = projection_views;
	  
     //I believe, we only need one layer, and that each sub-display is in a view, rather than layer
     uint32_t layer_count = projection_layer_count;
     const XrCompositionLayerBaseHeader* layers[layer_count];
     for (int i=0; i<projection_layer_count; i++){
	  layers[i] = (XrCompositionLayerBaseHeader *)&projection_layers[i];
     }

     //End frame
     XrFrameEndInfo xr_frame_end_info = {
	  .type = XR_TYPE_FRAME_END_INFO,
	  .next = NULL,
	  .displayTime = xr_frame_state.predictedDisplayTime,//XR frame state tells us when to render it
	  .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
	  .layerCount = projection_layer_count,
	  .layers = (const XrCompositionLayerBaseHeader * const*)&layers
     };

     xr_result = xrEndFrame(*xr_session_ptr, &xr_frame_end_info);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "end OpenXR frame");
	  return 1;
     }

     //frame_time_message_from(frame_time, "Submitted frame", "previous frame");

     return 0;
}

typedef struct vk_framewait {
     //Should be timeline semaphore
     //Seems to be most likely to be fastest way to signal...
     //We could submit a new queue that is empty, but even with it not being one bit, wouldn't this be faster?
     //hello_xr seems to only bother starting the rendering at all after the image has already been acquired.
     //Edit: TODO: Do this AFTER we have a functioning program
     //VkSemaphore frame_output_ready;
     //VkSemaphore frame_end;
     VkFence frame_rendered;
} vk_framewait;

//TODO: Just pass vk_device directly? 
int init_vk_framewait(vk_device_wrapper* vk_wdevice, vk_framewait* framewait){
     // Return variables
     //VkResult vk_result;
     
     //TODO: Semaphores
     /*VkSemaphoreCreateInfo semaphore_createinfo = {
	  .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0
     };*/

     if (init_unsignalled_fence(vk_wdevice, &framewait->frame_rendered)){
	  return 1;
     }

     return 0;
}

void destroy_vk_framewait(vk_device_wrapper* vk_wdevice, vk_framewait* framewait){
     //TODO: Semaphores
     free_fence(vk_wdevice, &framewait->frame_rendered);
}

int submit_render(XrSession *xr_session_ptr,
		  XrViewConfigurationType xr_vct, XrSpace *reference_space_view,
		  XrMatrix4x4f* model, XrMatrix4x4f* view_projection,
		  struct time_wrapper *frame_time,
		  vk_device_wrapper *vk_wdevice,
		  vk_framewait* sync_info, uint32_t render_queue_index,
		  uint32_t num_submit_infos, VkSubmitInfo* vk_submit_info, xr_swapchains_wrapper *swapchains){
     // Return variables
     XrResult xr_result;
     VkResult vk_result;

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

     // Get view number, and views for FOV (and later, to know where to render things from)
     //TODO: Do we need to do this every time? xrCreateReferenceSpace fails when done too much, so maybe this is not supposed to be ran many times either
     XrViewLocateInfo xr_view_locate_info = {
	  .type = XR_TYPE_VIEW_LOCATE_INFO,
	  .next = NULL,
	  //TODO: Link with other code
	  .viewConfigurationType = xr_vct,
	  .displayTime = xr_frame_state.predictedDisplayTime,
	  .space = *reference_space_view
     };
     XrViewState xr_view_state = {
	  .type = XR_TYPE_VIEW_STATE
     };
     uint32_t xr_view_count;
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       0, &xr_view_count, NULL);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "retrieve OpenXR view count");
	  return 1;
     }
     XrView xr_views[xr_view_count];
     for (int i=0; i<xr_view_count; i++){
	  xr_views[i].type = XR_TYPE_VIEW;
     }
     xr_result = xrLocateViews(*xr_session_ptr, &xr_view_locate_info, &xr_view_state,
			       xr_view_count, &xr_view_count, xr_views);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "retrieve OpenXR views");
	  return 1;
     }
     
     //Make our projection views and start to render using them as input
     XrCompositionLayerProjectionView projection_views[xr_view_count];
     for (uint32_t i=0; i<xr_view_count; i++){
	  
	  //We'll wait until later to acquire it, since the next image 
	  projection_views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
	  projection_views[i].next = NULL;
	  projection_views[i].pose = xr_views[i].pose;
	  projection_views[i].fov = xr_views[i].fov;
	  projection_views[i].subImage.swapchain = swapchains->swapchain[i].swapchain_xr;
	  //Keep this at 0, I think
	  //This is the sub image. Pose is already set in `.pose`
	  projection_views[i].subImage.imageRect.offset.x = 0;
	  projection_views[i].subImage.imageRect.offset.y = 0;
	  projection_views[i].subImage.imageRect.extent.width = swapchains->swapchain[i].width;
	  projection_views[i].subImage.imageRect.extent.height = swapchains->swapchain[i].height;
	  //Yeah, this needs to be vc_info->image_layers[i], with i being our index in image_count
	  //But we don't have vc_info yet.
	  //So let's use 0 for now, because it is 0
	  projection_views[i].subImage.imageArrayIndex = 0;

	  if ((!swapchains->static_render)||(!swapchains->rendered)){
               //TODO: Start graphics work for this view
	       //vk_result = vkQueueSubmit(
	       
	       /*render_colour_pattern_projection_cpu_vk(&projection_views[i], vk_wdevice, vk_cmd_buf,
		 &swapchain_imgs[i]);*/
	       
	       //Start getting swapchain images to render to
	       char acquire_swapchains_successful = 0;
	       //HERE! This, I think, is what is needed to determine where to render to. 
	       uint32_t swapchain_index;
	       //TODO: Ensure that this works
	       uint32_t swapchain_layer_count = swapchains->swapchain[i].layers;
	       fprintf(stderr, "Number of layers for swapchain %u: %u\n", i, swapchain_layer_count);
	       //For future use? The previous name of swapchain_layer_count was swapchain_img_count
	       //fprintf(stderr, "Number of swapchain images for swapchain %u: %u\n", i, 
	       for (uint32_t j=0; j<swapchain_layer_count; j++){
		    xr_result = xrAcquireSwapchainImage(swapchains->swapchain[i].swapchain_xr, NULL, &swapchain_index);
		    if (XR_FAILED(xr_result)){
			 if (xr_result == XR_ERROR_CALL_ORDER_INVALID){
			      //fprintf(stderr, "XR_ERROR_CALL_ORDER_INVALID. We probably have a static image swapchain but have rendered to it more than once. We'll just ignore this and not bother rendering to it. ");
			      return 1;
			      acquire_swapchains_successful = 1;
			 } else {
			      error_openxr_message(xr_result, "acquire swapchain image.");
			      return 1;
			 }
		    }
	       }
	       fprintf(stdout, "acquire_swapchain_successful: %d. xr_frame_state.shouldRender: %d. \n",
		       acquire_swapchains_successful, xr_frame_state.shouldRender);
	  }
     }
     //Next loop to wait for swapchain images to be available and signal semaphore
     //Even if they render at different times, I don't think we need an extra thread for these loops,
     //Because OpenXR wants us to submit the frame after both are done.
     //Would it even effect things if one was earlier than the other?
     if ((!swapchains->static_render)||(!swapchains->rendered)){
	  for (uint32_t i=0; i<xr_view_count; i++){
	       //Generate and push view-projection matrix
	       XrMatrix4x4f tmp4x4f;
	       //View matrix
	       XrMatrix4x4f view;
	       XrPosef view_pose = projection_views[i].pose;
	       XrVector3f scale = {1, 1, 1};
	       XrMatrix4x4f_CreateTranslationRotationScale(&tmp4x4f, &view_pose.position, &view_pose.orientation, &scale);
	       XrMatrix4x4f_InvertRigidBody(&view, &tmp4x4f);
	       //Projection matrix
	       XrMatrix4x4f projection;
	       //Last two values are near-precision, and far-precision
	       //Since we plan to eventually automatically cull all geometry after a certain distance in favour of an HDRI, let's leave the far distance at only 1024 meters.
	       //TODO: Lower this value to the nearest possible without compromising stereoscopy.
	       XrMatrix4x4f_CreateProjectionFov(&projection, GRAPHICS_VULKAN, projection_views[i].fov, 0.01, 1024);
	       //Combine into view-projection matrix
	       //TODO: Learn this math better. Can we reverse the operands? It looks like it is not possible.
	       XrMatrix4x4f_Multiply(view_projection, &projection, &view);
	       //Send view-projection matrix to GPU
	       //Model matrix will be sent along with vertex coordinates. 
	       
	       //Wait for swapchain image to be available
	       struct XrSwapchainImageWaitInfo swapchain_wait_info = {
		    .type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
		    .next = NULL,
		    .timeout = XR_INFINITE_DURATION
	       };
	       time_message("Waiting for swapchain image");
	       xr_result = xrWaitSwapchainImage(swapchains->swapchain[i].swapchain_xr, &swapchain_wait_info);
	       if (XR_FAILED(xr_result)){
		    error_openxr_message(xr_result, "run xrWaitSwapchainImage");
	       }
	       time_message("Finished waiting for swapchain image");

	       //TODO: Start queue submission earlier,
	       //Signal semaphore
	       //here
	  }
	  //For now (this depends on both images to be available:
	  vk_result = vkQueueSubmit(vk_wdevice->vk_queue_list.queue[render_queue_index], num_submit_infos, vk_submit_info, sync_info->frame_rendered);
	  if (vk_result<0){
	       error_vulkan_message(vk_result, "submit command buffer to graphics queue");
	  }
	  
	  //Release images after rendering is done
     
	  //Wait for fence that rendering is done
	  //TODO: Split this into another thread so multiple frames can be in-flight
	  //Limit for frames in-flight should be however many pipeline stages we have
	  //So that, if any pipeline stages do not use the same resources, they can be worked on in parallel
	  uint64_t max_wait_time = UINT64_MAX;
	  {
	       int error = 0;
	       vk_result = vkWaitForFences(vk_wdevice->vk_device, 1, &sync_info->frame_rendered, VK_TRUE, max_wait_time);
	       if (vk_result == VK_TIMEOUT){
		    fprintf(stderr, "Error: Frame rendering took too longer than maximum render time %lu\n", max_wait_time);
		    error = 1;
	       } else if (vk_result != VK_SUCCESS){
		    error_vulkan_message(vk_result, "wait for Vulkan fence");
		    error = 1;
	       }
	       vk_result = vkResetFences(vk_wdevice->vk_device, 1, &sync_info->frame_rendered);
	       if (vk_result != VK_SUCCESS){
		    error_vulkan_message(vk_result, "reset Vulkan commmand buffer");
		    error = 1;
	       }
	       if (error){
		    return error;
	       }
	  }
	  swapchains->rendered = 1;
	  for (uint32_t i=0; i<xr_view_count; i++){
	       //Release image
	       xrReleaseSwapchainImage(swapchains->swapchain[i].swapchain_xr, NULL);
	  }
     }
     
     //Make our projection layer
     //Put in an array in case we want more sometime later
     uint32_t projection_layer_count = 1;
     XrCompositionLayerProjection projection_layers[projection_layer_count];
     projection_layers[0].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
     projection_layers[0].next = NULL;
     projection_layers[0].layerFlags = XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
     //TODO Note: Another use of the reference space is actually here
     projection_layers[0].space = *reference_space_view;
     projection_layers[0].viewCount = xr_view_count;
     projection_layers[0].views = projection_views;
	  
     //I believe, we only need one layer, and that each sub-display is in a view, rather than layer
     uint32_t layer_count = projection_layer_count;
     const XrCompositionLayerBaseHeader* layers[layer_count];
     for (int i=0; i<projection_layer_count; i++){
	  layers[i] = (XrCompositionLayerBaseHeader *)&projection_layers[i];
     }

     //End frame
     XrFrameEndInfo xr_frame_end_info = {
	  .type = XR_TYPE_FRAME_END_INFO,
	  .next = NULL,
	  .displayTime = xr_frame_state.predictedDisplayTime,//XR frame state tells us when to render it
	  .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
	  .layerCount = projection_layer_count,
	  .layers = (const XrCompositionLayerBaseHeader * const*)&layers
     };

     xr_result = xrEndFrame(*xr_session_ptr, &xr_frame_end_info);

     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "end OpenXR frame");
	  return 1;
     }

     //frame_time_message_from(frame_time, "Submitted frame", "previous frame");

     return 0;
}

struct mvp_pushconstant{
     XrMatrix4x4f view_projection;
     XrMatrix4x4f model;
};

int render_col_verts_loop(XrSession *xr_session_ptr,
			  XrViewConfigurationType xr_vct, XrSpace *reference_space_view,
			  struct time_wrapper *frame_time,//Make sure to have pipeline_count pipelines
			  vk_device_wrapper *vk_wdevice, VkCommandBuffer vk_cmd_buf,
			  VkPipeline* pipelines, VkPipelineLayout* pipeline_layout,
                          //Create the framebuffers after the created pipeline:
			  //https://vulkan-tutorial.com/Drawing_a_triangle/Drawing/Framebuffers
			  //This is then used to create VkRenderPassBeginInfo
			  //We have 1 for each swapchain, therefore 1 per view
			  //TODO: Put col_vert_count in col_verts itself
			  uint32_t col_vert_count, col_verts_device* col_verts,
			  xr_swapchains_wrapper *swapchains, VkRenderPass* render_passes, vk_framewait* framewait){
     //I can't figure out how to retrieve user IPD
     //My guess, is that the answer is "you don't", and that it should be hard-coded
     //The same answer for how to render multiple materials in one render pass
     //(Though, for that I guess a workaround could be custom shaders)
     //float user_ipd = 0.035; //3.5 cm
     //float eye_offset_right = user_ipd/2;
     //float eye_offset_left = -eye_offset_right;
     
     //Return variables
     VkResult vk_result;

     //TODO: Make this not hardcoded
     uint32_t render_queue_index = vk_wdevice->vk_queue_list.graphics_queue_index;

     //Model-View-Projection matrices storage (we need to reference these in the shader)
     struct mvp_pushconstant mvp_pushconstant;
       
     //Start command buffer
     if (init_primary_vk_command_buffer(0, vk_cmd_buf)){
	  //This function has its own error message, so an fprintf is not needed here
	  return 1;
     }
     time_message("Initialised primary Vulkan command buffer");

     //Record to command buffer

     //Can we do these... not once per render pass?
     //Looks like we can
     //TODO: Make underlying data structure an array too
     VkBuffer col_verts_buffer[2];
     VkDeviceSize buf_offsets[2] = {0};
     col_verts_buffer[0] = col_verts->verts.buffer;
     col_verts_buffer[1] = col_verts->cols.buffer;
     vkCmdBindVertexBuffers(vk_cmd_buf, 0, 2, col_verts_buffer, buf_offsets);
     //As col_verts is only one object, currently its transformation will be hard-coded
     XrVector3f translation = {0, 1, 0};
     XrQuaternionf rotation = {1, 0, 0, 0};
     XrVector3f scale = {1, 1, 1};
     XrMatrix4x4f_CreateTranslationRotationScale(&(mvp_pushconstant.model), &translation, &rotation, &scale);
     
     uint32_t clear_value_count = 1;
     VkClearValue clear_values[clear_value_count];
     for (uint32_t i=0; i<clear_value_count; i++){
	  //All including alpha are 0
	  //Since we want to be able to be transparent for AR
	  //TODO: If these are hardcoded differently, they don't seem to actually change the colour. Why? 
	  for (unsigned char j = 0; j<4; j++){
	       clear_values[i].color.float32[j] = 0;
	       clear_values[i].color.int32[j] = 0;
	       clear_values[i].color.uint32[j] = 0;
	  }
	  //Sure, this will be 0 too
	  clear_values[i].depthStencil.depth = 0;
	  //TODO: Should I put this as 1, or 0?
	  clear_values[i].depthStencil.stencil = 0;
     }
     uint32_t view_count = swapchains->count;
     VkRenderPassBeginInfo render_pass_begininfo[view_count];
     //WARNING: Currently assumes multiview is disabled
     //Todo: Make work with multiview
     //Let's print the values of the pipelines in two places to see if they go through
     for (uint32_t i=0; i<view_count; i++){
	  fprintf(stderr, "Value of pipelines[%d]: %p\n", i, pipelines[i]);
     }
     for (uint32_t i=0; i<view_count; i++) {
	  //All time_messages here are debug and should be removed when it is working
	  time_message("loop %u", i);
	  //Create render pass
	  
	  //Create render pass bgin info
	  render_pass_begininfo[i].sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	  render_pass_begininfo[i].pNext = NULL;
	  //Yes, these two are not specified as a pointers
	  //Must be those kinds of properties that is in fact a pointer in themselves
	  render_pass_begininfo[i].renderPass = render_passes[i];
	  render_pass_begininfo[i].framebuffer = *(swapchains->swapchain[i].framebuffer_vk);
	  render_pass_begininfo[i].renderArea.offset.x = 0;
	  render_pass_begininfo[i].renderArea.offset.y = 0;
	  render_pass_begininfo[i].renderArea.extent.width = swapchains->swapchain[i].width;
	  render_pass_begininfo[i].renderArea.extent.height = swapchains->swapchain[i].height;
	  render_pass_begininfo[i].clearValueCount = clear_value_count;
	  render_pass_begininfo[i].pClearValues = clear_values;


	  time_message("Beginning render pass");
	  //No, we do NOT need two command buffers.
	  //Both of these passes go in the same command buffer =(⌐■ω■)= !
	  //TODO: Subpasses
	  vkCmdBeginRenderPass(vk_cmd_buf, &render_pass_begininfo[i], VK_SUBPASS_CONTENTS_INLINE);
	  time_message("Began render pass");
	  //What happens if I add
	  //vkCmdBindVertexBuffers(vk_cmd_buf, 0, 2, col_verts_buffer, buf_offsets);
	  //time_message("Bound vertex buffers in-loop");
	  //Huh, it works
	  //Fails here v
	  vkCmdBindPipeline(vk_cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[i]);
	  time_message("Bound pipeline");
	  //Fails there ^
	  //Push constants
	  vkCmdPushConstants(vk_cmd_buf, *pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(struct mvp_pushconstant), (void*)&mvp_pushconstant);
	  //Draw once per render pass
	  vkCmdDraw(vk_cmd_buf, col_vert_count, 1, 0, 0);
	  time_message("vkCmdDraw");
	  vkCmdEndRenderPass(vk_cmd_buf);
     }
     
     time_message("Wrote to command buffer. Ending command buffer recording");

     //End recording
     vk_result = vkEndCommandBuffer(vk_cmd_buf);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "end Vulkan command buffer");
     }

     VkSubmitInfo col_verts_submit_info = {
	  .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
	  .pNext = NULL,
	  //TODO: Wait semaphores? Or, maybe we'll just use events?
	  .waitSemaphoreCount = 0,
	  .pWaitSemaphores = NULL,
	  .pWaitDstStageMask = NULL,
	  .commandBufferCount = 1,
	  .pCommandBuffers = &vk_cmd_buf,
	  .signalSemaphoreCount = 0,
	  .pSignalSemaphores = NULL
     };

     //Start render loop using command buffer
     time_message("Starting render loop");
     looping = 1;
     while (looping) {
	  if (submit_render(xr_session_ptr, xr_vct, reference_space_view,
			    &(mvp_pushconstant.model), &(mvp_pushconstant.view_projection),
			    frame_time, vk_wdevice,
			    framewait, render_queue_index,
			    1, &col_verts_submit_info, swapchains)){
	       fprintf(stderr, "Error: Could not render frame!\n");
	       return 1;
	  }
	  time_message("Rendered frame");
     }

     //TODO: Do we need to free the command buffer here?

     return 0;
}

int render_coltriangle_loop(XrSession *xr_session_ptr,
			    XrViewConfigurationType xr_vct, XrSpace *reference_space_view,
			    struct time_wrapper *frame_time,//Remember: pipeline_cuont pipelines
			    vk_device_wrapper *vk_wdevice, VkCommandBuffer vk_cmd_buf,
			    VkPipeline* vk_pipelines, VkPipelineLayout* pipeline_layout,
			    xr_swapchains_wrapper *swapchains, VkRenderPass* render_passes, vk_framewait* framewait){
     col_verts_device coltriangle;
     if (create_coltriangle(vk_wdevice, vk_cmd_buf, &coltriangle)){
	  fprintf(stderr, "Error: Could not create colour triangle!\n");
	  return 1;
     }
     time_message("Created coltriangle");

     if (render_col_verts_loop(xr_session_ptr, xr_vct, reference_space_view,
			       frame_time, vk_wdevice, vk_cmd_buf,
			       vk_pipelines, pipeline_layout,
			       3, &coltriangle, swapchains, render_passes, framewait)){
	  free_col_verts_device(vk_wdevice, &coltriangle);
	  return 1;
     }

     free_col_verts_device(vk_wdevice, &coltriangle);
     return 0;
}

void zero_fill_uint32(size_t count, uint32_t* uints){
     for (size_t i=0; i<count; i++){
	  uints[i] = 0;
     }
}

//Pre-scans many resolutions there are (and therefore how many images to have)
// so that an array can be allocated for fill_multiview_image_counts()
// without having to use malloc, realloc, or having an array size larger than the actual amount of images
//If this function is modified, it is likely that fill_multiview_image_counts should be modified at the same time, as they share essentially the same algorithm
//One image, per resolution
//TODO: Actually, we need more than one image per resolution if there are more than 8 multiview images for it
//Rename resolution_count to resimg_count
void get_multiview_image_count(view_configuration_info* vc_info){
     uint32_t view_count = vc_info->view_count;
     XrViewConfigurationView* vcvs = vc_info->vcvs;
     //Equivilent to vc_info->image_sizes
     uint32_t widths[view_count];
     uint32_t heights[view_count];
     //Equivilent to vc_info->image_layers
     uint32_t layers_per_res[view_count];
     //resolution_count is equivilent to resolutions_added in fill_multiview_image_counts
     uint32_t resolution_count = 0;
     for (uint32_t i = 0; i<view_count; i++){
	  unsigned char found_match = 0;
	  fprintf(stderr, "Scanning for existing resolutions for view %d in %d resolutions...\n", i, resimg_count);
	  uint32_t j;
	  for (j = 0; j<resolution_count&&!found_match; j++){
	       if (vcvs[i].recommendedImageRectWidth == widths[j] && vcvs[i].recommendedImageRectHeight == heights[j]){
		    found_match = 1;
		    break;
	       }
	  }
	  if (found_match){
	       layers_per_res[j]++;
	       fprintf(stderr, "Found match %d for view %d in resolution %d: %dx%d!\n", layers_per_res[j], i, j, widths[j], heights[j]);
	  } else {
	       widths[resolution_count] = vcvs[i].recommendedImageRectWidth;
	       heights[resolution_count] = vcvs[i].recommendedImageRectHeight;
	       fprintf(stderr, "No match found! Added %dx%d to resolution list.\n", widths[resolution_count], heights[resolution_count]);
	       resolution_count++;
	  }
     }
     //PLACE 4 I AM WORKING
     //HERE IS WHERE I AM WORKING
     //We need to split resolutions_added into resimg_count, such that there is one resimg, per 8 image layers that share the same resolution (due to multiview limit of 8 layers per multiview)
     //We will then need to go to the graphics pipeline creation thread "PLACE 1 I AM WORKING" and ensure that there is one render_pass_createinfo per resimg
     //In "PLACE 2 I AM WORKING", we are switching use_multiview to be an array per each image, instead of one value.
     //We may want to replace this with a pViewMasks...
     //OH! Is subpassCount... should we have one per each image that shares the same resolution? Is that how one uses more than 8?
     //FIGURE THIS OUT
     //PLACE 3 I AM WORKING is another place, where a frame should be open. It is important for understanding the flow of variables of how many images there are
     vc_info->image_count = resimg_count;
}

//Scan for resolutions, and put them in the image_sizes array
//     and, for each image size, count how many images share it so we can add that many layers, for each resolution
//  Edit: If there are more than 8 image layers per resimg, add a new resimg per each 8
//For each image, the layer count of it should coorespond to however many images share that resolution.
//Warning: vc_info->needed_image_sizes[] and vc_info->needed_image_layers[] both must be at least resolution_count long
//If this function is modified, it is likely that get_multiview_image_count should be modified at the same time, as they share essentially the same algorithm
void fill_multiview_image_counts(view_configuration_info* vc_info){
     uint32_t view_count = vc_info->view_count;
     XrViewConfigurationView* vcvs = vc_info->vcvs;
     //These are the arrays, which we must fill
     //imgsizes is equivilent to the widths and heights arrays in get_multiview_image_count
     imgsize* imgsizes = vc_info->image_sizes;
     uint32_t* image_layers = vc_info->image_layers;
     //resolutions_added is equivilent to resolution_count in get_multiview_image_count()
     uint32_t resolutions_added = 0;
     for (uint32_t i = 0; i<view_count; i++){
	  unsigned char found_match = 0;
	  fprintf(stderr, "Scanning for existing resolutions for view %d in %d resolutions...\n", i, resolutions_added);
	  //For this image, check to see if any existing resolutions have its resolution
	  //If it does, we should add one to the number of images (image layers) that share that resolution
	  //Otherwise, add the resolution to the list
	  //In the first iteration, this will not run as no new resolutions have been added
	  uint32_t j; //j is the index of an existing resolution
	  for (j = 0; j<resolutions_added&&!found_match; j++){
	       if (vcvs[i].recommendedImageRectWidth == imgsizes[j].width && vcvs[i].recommendedImageRectHeight == imgsizes[j].height){
		    found_match = 1;
		    fprintf(stderr, "Found match for resolution %d: %dx%d!\n", j, imgsizes[j].width, imgsizes[j].height);
		    break;
	       }
	  }
	  if (found_match){
	       image_layers[j]++;
	       fprintf(stderr, "Found match %d for view %d in resolution %d: %dx%d!\n", image_layers[j], i, j, imgsizes[j].width, imgsizes[j].height);
	  } else {
	       image_layers[resolutions_added] = 1;
	       imgsizes[resolutions_added].width = vcvs[i].recommendedImageRectWidth;
	       imgsizes[resolutions_added].height = vcvs[i].recommendedImageRectHeight;
	       fprintf(stderr, "No match found for resolution %d! Added %dx%d to resolution list.\n", i, imgsizes[resolutions_added].width, imgsizes[resolutions_added].height);
	       resolutions_added++;
	  }
     }
}

void one_fill_vcinfo_image_counts(view_configuration_info* vc_info){
     uint32_t image_count = vc_info->image_count;
     imgsize* image_sizes = vc_info->image_sizes;
     uint32_t* image_layers = vc_info->image_layers;
     XrViewConfigurationView* vcvs = vc_info->vcvs;
     for (uint32_t i=0; i<image_count; i++){
	  image_sizes[i].width = vcvs[i].recommendedImageRectWidth;
	  image_sizes[i].height = vcvs[i].recommendedImageRectHeight;
	  image_layers[i] = 1;
     }
}
	  

//Use multiview only if an image has more than one layer
//The output should either be 1, or 0, so it is easily multiplied
void vc_info_init_use_multiview(view_configuration_info* vc_info){
     uint32_t image_count = vc_info->image_count;
     uint32_t* image_layers = vc_info->image_layers;
     for (uint32_t i=0; i<image_count; i++){
	  if (image_layers[i]>1){
	       vc_info->use_multiview = 1;
	       return;
	  }
     }
     vc_info->use_multiview = 0;
}

struct create_graphics_pipeline_thread {
     //vc_info_wait_threads
     XrInstance *xr_instance_ptr;
     view_configuration_info* vc_info;
     //device_wait_threads
     //vk_device wrapper also includes the pipeline count initiated during vc_info_wait_threads
     vk_device_wrapper* vk_wdevice_ptr;
     //We create our pipeline layout here
     //Linking to main so that we can free it
     //TODO: Link to global_closeobjs
     VkPipelineLayout* pipeline_layout;
     //session_format_wait_threads
     XrSession *xr_session_ptr;
     int64_t* img_format;//TODO: merge with vc_info
     //Output variables; pthread_join
     //We initialise reference_space_view from within this thread
     //Since we won't use it (for rendering) until we join it back with the main thread
     XrSpace *reference_space_view_ptr;
     //Threads depending on main output
     wait_threads* render_pass_wait_threads;
     //Main output
     unsigned char* render_passes_ready;
     VkRenderPass** vk_render_passes_ptr_ptr;
     VkPipeline** vk_pipelines_ptr_ptr;
     /*uint32_t shader_count;
     char** shader_paths;
     VkShaderModule* shader_modules;*/
};

void *create_graphics_pipeline_thread(void *in_void){
     
     //Return variables
     XrResult xr_result;
     VkResult vk_result;
     
     struct create_graphics_pipeline_thread* in_struct = (struct create_graphics_pipeline_thread*)in_void;
     
     
     //Stage 1: Load shader files

     //Which files we load
     char* shader_path_col_vert_vert = "col_vert_vert.spv";
     uint32_t vertex_shader_index = 0;
     char* shader_path_col_vert_frag = "col_vert_frag.spv";
     uint32_t fragment_shader_index = 1;
     uint32_t shader_count = 2;
     char* vk_shader_paths[shader_count];
     vk_shader_paths[vertex_shader_index] = shader_path_col_vert_vert;
     vk_shader_paths[fragment_shader_index] = shader_path_col_vert_frag;

     //Variables (Todo: Make this comment better)
     int shader_file_fd;
     off_t shader_file_end;
     uint32_t* shader_bufs[shader_count];
     size_t shader_buf_sizes[shader_count];
     for (uint32_t i=0; i<shader_count; i++){
	  //Open shader file
	  //Todo: Should I use O_DIRECT for this? 
	  shader_file_fd = open(vk_shader_paths[i], O_RDONLY);
	  if (shader_file_fd<0){
	       //TODO: Make this say which file it is reading
	       perror("Failed to load shader file");
	       //Cast exit value as pointer
	       //Because we would lose it if we actually pointed to an exit value on the stack
	       //Which would be erased as soon as the thread exits
	       pthread_exit((void *)1);
	  }

	  //Get size of shader file
	  shader_file_end = lseek(shader_file_fd, 0, SEEK_END);
	  if (shader_file_end<0){
	       perror("Failed to seek end of shader file");
	       pthread_exit((void *)1);
	  }

	  //Allocate a buffer for it
	  //On the heap, so that even with a massive shader file we do not get a stack overflow
	  //Allocate in blocks of uint32 
	  //(shader_file_size%4>0) should hopefully resolve to 1
	  //Todo: Check that this works as expected.
	  size_t buffer_uint32_count = shader_file_end/4+((shader_file_end%4)>0);
	  shader_buf_sizes[i] = buffer_uint32_count*sizeof(uint32_t);
	  shader_bufs[i] = malloc(shader_buf_sizes[i]);
	  //Make sure our buffer is initialised with zeros so that no nonsense data can get through
	  //Todo: Is this even necessary? Is SPIR-V always aligned to uint32 anyway and therefore will always use the entire space?
	  zero_fill_uint32(buffer_uint32_count, shader_bufs[i]);
	  //Generally, performance probably doesn't matter much in this part of the function, since it is running in the background while we wait for the vk_device to be initialised

	  //Read entire contents of the file
	  if (lseek(shader_file_fd, 0, SEEK_SET)<0){
	       perror("Failed to seek start of shader file");
	       pthread_exit((void *)1);
	  }
	  if(read(shader_file_fd, shader_bufs[i], shader_file_end)<0){
	       perror("Failed to read shader file");
	       pthread_exit((void *)1);
	  }

	  //Close file
	  if (close(shader_file_fd)<0){
	       perror("Could not close shader file");
	       pthread_exit((void *)1);
	  }
     }
     time_message("Loaded shader files");

     //Prepare structs and variables to create shader modules
     VkShaderModule shader_modules[shader_count];
     //Don't init codeSize or pCode yet; that is for the second for loop (after our vk_device is initialised)
     VkShaderModuleCreateInfo shader_module_create_info = {
	  .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0
     };

     //Create shader stages
     //(This is not in the previous for loop in case we want multiple stages using the same module)
     char* entrypointname_main = "main";
     VkPipelineShaderStageCreateInfo shader_stages[shader_count];
     //Initial variables that are the same for all our stages
     //Could move some of these out later as we have more custom stages
     for (uint32_t i=0; i<shader_count; i++){
	  shader_stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	  shader_stages[i].pNext = NULL;
	  shader_stages[i].flags = 0;
	  //Basically the name of the "function", called an "entrypoint" in Vulkan terminology, that we are calling when we call the shader
	  //It can be used to have multiple shaders in a single module
	  shader_stages[i].pName = entrypointname_main;
	  //This can be NULL, so we will leave it at that until it is needed to write the program more quickly
	  shader_stages[i].pSpecializationInfo = NULL;
     }

     
     //Initialise VkPipelineVertexInputStateCreateInfo
     //This is where we initialise how our vertex pipeline connects to our input buffers
     VkPipelineVertexInputStateCreateInfo vertex_input_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0
     };
     
     uint32_t col_vert_input_binding_count = 2;
     uint32_t col_vert_input_attribute_count = 2;
     
     //Create vertex binding descriptions
     vertex_input_state.vertexBindingDescriptionCount = col_vert_input_binding_count;
     VkVertexInputBindingDescription col_vert_input_bindings[col_vert_input_binding_count];
     col_vert_input_bindings[0].binding = 0;
     col_vert_input_bindings[0].stride = sizeof(vec4);
     col_vert_input_bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
     col_vert_input_bindings[1].binding = 1;
     col_vert_input_bindings[1].stride = sizeof(rgba32);
     col_vert_input_bindings[1].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
     vertex_input_state.pVertexBindingDescriptions = col_vert_input_bindings;

     //Create vertex attribute descriptions
     vertex_input_state.vertexAttributeDescriptionCount = col_vert_input_attribute_count;
     VkVertexInputAttributeDescription col_vert_input_attributes[col_vert_input_attribute_count];
     col_vert_input_attributes[0].location = 0;
     col_vert_input_attributes[0].binding = 0;
     col_vert_input_attributes[0].format = VK_FORMAT_R32G32B32A32_SFLOAT;
     col_vert_input_attributes[0].offset = 0;
     col_vert_input_attributes[1].location = 1;
     col_vert_input_attributes[1].binding = 1;
     col_vert_input_attributes[1].format = VK_FORMAT_R8G8B8A8_UINT;
     col_vert_input_attributes[1].offset = 0;
     vertex_input_state.pVertexAttributeDescriptions = col_vert_input_attributes;



     //Initialise VkPipelineInputAssemblyStateCreateInfo
     VkPipelineInputAssemblyStateCreateInfo input_assembly_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
	  //Todo: When we actually are loading in geometry, make _possibly_ this VK_TRUE? 
	  //Todo: We can use the thing... as specified in https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkPipelineInputAssemblyStateCreateInfo.html, the command vkCmdDrawIndexed will probably be useful to save PCI-E bandwidth
	  .primitiveRestartEnable = VK_FALSE
     };


     //We are not using tesallation, so VkPipelineTessellationStageCreateInfo can be ignored?


     //Create VkPipelineRasterizationStateCreateInfo
     VkPipelineRasterizationStateCreateInfo rasterization_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  //Useful for cases like shadow maps
	  //Not necessary for our simple test render
	  .depthClampEnable = VK_FALSE,
	  //Disables passing geometry to the rasterizer
	  //We want it passed to the rasterizer, so will not enable this disabling
	  .rasterizerDiscardEnable = VK_FALSE,
	  //Basically let's us draw normally, wireframe, or even just the individual points that make up the poly! 
	  .polygonMode = VK_POLYGON_MODE_FILL,
	  //Ooh, cool! We can do backface-culling, OR front-face culling too!
	  //See https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkCullModeFlagBits.html
	  //I've been wondering how I might change the value of something based on the depth to its back face
	  //I guess this is how!
	  //Anyways, this is a test render with only one triangle that will always be in view, so don't cull
	  .cullMode = VK_CULL_MODE_NONE,
	  //Basically decides how we decide what a "front" or "back" face is.
	  //https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkFrontFace.html
	  //We are going clockwise for our test triangle so I guess we will set it as VK_FRONT_FACE_CLOCKWISE
	  .frontFace = VK_FRONT_FACE_CLOCKWISE,
	  //We are not using any of these yet
	  //It is for depth sampling but we are only testing colours
	  .depthBiasEnable = VK_FALSE,
	  //Adds, we would want it to stay the same if it used it
	  .depthBiasConstantFactor = 0,
	  //Not sure exactly what this is or what determines if it is maximum or minimum, but it's some kind of max or min, so let's just keep 0
	  .depthBiasClamp = 0,
	  //Scaler? Let's just scale it by 1
	  .depthBiasSlopeFactor = 1,
	  //Useful for rendering lines, but we are not rendering any lines yet
	  //Making lines wider than 1 reguires enabling the wideLines GPU feature: https://vulkan-tutorial.com/Drawing_a_triangle/Graphics_pipeline_basics/Fixed_functions
	  //"The Vulkan spec states: If the pipeline is being created with pre-rasterization shader state, and the wide lines feature is not enabled, and no element of the pDynamicStates member of pDynamicState is VK_DYNAMIC_STATE_LINE_WIDTH, the lineWidth member of pRasterizationState must be 1.0 (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/html/vkspec.html#VUID-VkGraphicsPipelineCreateInfo-pDynamicStates-00749)"
	  .lineWidth = 1
     };


     //Create VkPipelineMultisampleStateCreateInfo
     VkPipelineMultisampleStateCreateInfo multisample_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
	  .sampleShadingEnable = VK_FALSE,
	  .minSampleShading = 1,
	  .pSampleMask = NULL,
	  .alphaToCoverageEnable = VK_FALSE,
	  .alphaToOneEnable = VK_FALSE
     };

     //VkPipelineDepthStencilStateCreateInfo pDepthStencilState is "ignored if the pipeline has rasterization disabled or if the subpass of the render pass the pipeline is created against does not use a depth/stencil attachment." -- (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkGraphicsPipelineCreateInfo.html). Since we do not use a depth/stencil attachment yet, we can ignore this

     VkPipelineColorBlendAttachmentState color_blend_attachment = {
	  .blendEnable = VK_FALSE,
	  //Don't need these as it's VK_FALSE, so just placeholder
	  .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
	  .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
	  .colorBlendOp = VK_BLEND_OP_ADD,
	  .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
	  .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
	  .alphaBlendOp = VK_BLEND_OP_ADD,
	  //We do need this though
	  .colorWriteMask = VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT
     };

     //Not sure if this should be 1 or our number of views. Let's just leave it at 1 for now. 
     uint32_t attachments_count = 1;
     VkPipelineColorBlendAttachmentState attachments_array[attachments_count];
     for (uint32_t i=0; i<attachments_count; i++){
	  //Just assign? Maybe the compiler is smart and will optimise better than me
	  //Todo: Check if memcpy is faster
	  attachments_array[i] = color_blend_attachment;
     }
     
     VkPipelineColorBlendStateCreateInfo color_blend_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  //"If logic operations feature not enabled, logicOpEnable must be VK_FALSE. The Vulkan spec states: If the logic operations feature is not enabled, logicOpEnable must be VK_FALSE (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/html/vkspec.html#VUID-VkPipelineColorBlendStateCreateInfo-logicOpEnable-00606)"
	  .logicOpEnable = VK_FALSE,
	  .logicOp = VK_LOGIC_OP_CLEAR,
	  .attachmentCount = attachments_count,
	  .pAttachments = attachments_array,
	  .blendConstants = {1, 1, 1, 1}
     };

     //VkPipeLineDynamicStateCreateInfo
     VkPipelineDynamicStateCreateInfo dynamic_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  //We can change our resolution dynamically here!
	  //Let's just try multiview first, though
	  .dynamicStateCount = 0,
	  //Warning: If things break, make it a pointer to nowhere instead
	  .pDynamicStates = NULL
     };

     //Wait until we know what our resolutions are
     //This is out of order in terms of the struct, but in order in terms of when we can initialise it
     //Wait for view info
     view_configuration_info* vc_info = in_struct->vc_info;
     time_message("Waiting for view configuration info to be initialised");
     while (!(vc_info->initialised)){
	  /*if(raise(SIGSTOP)){
	       fprintf(stderr, "Failed to raise signal!\n");
	       pthread_exit((void*)1);
	  }*/
	  pause();
     }
     time_message("View configuration info and XR instance now available; continuing to create Vulkan pipelines");
     //render_passes_ptr is now available
     VkRenderPass* render_passes = *in_struct->vk_render_passes_ptr_ptr;
     //Also retrieve xr_instance_ptr
     //TODO: Rework this to have the same initialisation indicator as vc_info?
     XrInstance* xr_instance_ptr = in_struct->xr_instance_ptr;

     //Get function pointers
     PFN_xrConvertTimespecTimeToTimeKHR xrConvertTimespecTimeToTimeKHR = NULL;
     xr_result = xrGetInstanceProcAddr(*xr_instance_ptr, "xrConvertTimespecTimeToTimeKHR", (PFN_xrVoidFunction*)&xrConvertTimespecTimeToTimeKHR);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get function pointer for xrCreateVulkanInstanceKHR");
	  pthread_exit((void*)1);
     }
     time_message("Loaded function pointer for xrConvertTimespecTimeToTimeKHR");
     
     //Initialise VkPipelineViewportStateCreateInfo
     //IMPORTANT TODO: Enable multiple viewports
     uint32_t view_count = vc_info->view_count;
     //We will eventually use view_count to determine whether to enable multiview
     //Our output pipeline array should also be initialised at this point
     unsigned char use_multiview = vc_info->use_multiview;
     uint32_t per_pipeline_view_count;
     if (use_multiview){
	  per_pipeline_view_count = view_count;
     } else {
	  per_pipeline_view_count = 1;
     }
     //TODO: Integrate into vc_info
     uint32_t pipelines_count = in_struct->vk_wdevice_ptr->vk_pipeline_count;
     VkPipeline* vk_pipelines = *(in_struct->vk_pipelines_ptr_ptr);
     VkViewport array_viewports[per_pipeline_view_count];
     VkRect2D array_scissors[per_pipeline_view_count];
     //TODO: Make sure this weird use of the comma operator works right
     //Initially used `uint32_t width=0, uint32_t height=0, uint32_t i=0`, but this failed
     //Then tried `uint32_t width, height, i=0` like a weird combination of a multi-declaration,
     //but I fear that may not set everything to 0
     //So now I try uint32_t width=0, height=0, i=0, and it still compiles
     //Hopefully it works
     for (uint32_t width=0, height=0, i=0; i<per_pipeline_view_count; i++){
	  width = vc_info->vcvs[i].recommendedImageRectWidth;
	  height = vc_info->vcvs[i].recommendedImageRectHeight;
	  array_viewports[i].x = 0;
	  array_viewports[i].y = 0;
	  array_viewports[i].width = width;
	  array_viewports[i].height = height;
	  array_viewports[i].minDepth = 0;
	  array_viewports[i].maxDepth = 1;
	  array_scissors[i].offset.x = 0;
	  array_scissors[i].offset.y = 0;
	  array_scissors[i].extent.width = width;
	  array_scissors[i].extent.height = height;
     }
     VkPipelineViewportStateCreateInfo viewport_state = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  .viewportCount = per_pipeline_view_count,
	  .pViewports = array_viewports,
	  .scissorCount = per_pipeline_view_count,
 	  .pScissors = array_scissors
     };

     //In case device is already initialised, don't pause immediately
     //Instead, loop. If the device is not yet initialised, pause. Even if SIGCONT comes by mistake, we will just pause again and continue doing so until it is marked as initialised
     //SIGCONT should be made to run on all threads waiting for the vk_device to be free so that our SIGSTOP lock is released
     vk_device_wrapper* vk_wdevice = in_struct->vk_wdevice_ptr;
     time_message("Waiting for Vulkan device wrapper to be initialised...");
     while (!vk_wdevice->vk_device_initialised){
	  /*if(raise(SIGSTOP)){
	       fprintf(stderr, "Failed to raise signal!\n");
	       pthread_exit((void*)1);
	  }*/
	  pause();
     }
     time_message("Vulkan device wrapper now available; continuing to create Vulkan pipelines");
     
     //our vk_device is now initialised
     //We can now initialise everything depending on a vk_device
     VkDevice vk_device = vk_wdevice->vk_device;
     
     //Create shader modules
     for (uint32_t i=0; i<shader_count; i++){
	  shader_module_create_info.codeSize = shader_buf_sizes[i];
	  shader_module_create_info.pCode = shader_bufs[i];
	  vk_result = vkCreateShaderModule(vk_device, &shader_module_create_info, NULL, &shader_modules[i]);
	  free(shader_bufs[i]);
	  if (vk_result<0){
	       error_vulkan_message(vk_result, "create shader module %u", i);
	       pthread_exit((void*)1);
	  }
     }
     time_message("Created shader modules");

     //Shader stage initialisation info
     //Put here because we are actually copying the values from the array, rather than merely linking them
     //And they are not ready until now
     //col_vert vertex shader stage
     shader_stages[vertex_shader_index].stage = VK_SHADER_STAGE_VERTEX_BIT;
     shader_stages[vertex_shader_index].module = shader_modules[vertex_shader_index];
     //col_vert fragment shader stage
     shader_stages[fragment_shader_index].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
     shader_stages[fragment_shader_index].module = shader_modules[fragment_shader_index];

     
     //Create pipeline layout
     //This is used to specity uniform values
     VkPipelineLayout* pipeline_layout = in_struct->pipeline_layout;
     //for our Model-View-Projection matrix push constants
     //Eventually we may want to put the model matrices in a uniform, but for now, we just use a push-constant
     VkPushConstantRange mvp_push_constant_range = {
	  .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
	  .offset = 0,
	  .size = sizeof(struct mvp_pushconstant)
     };
     VkPipelineLayoutCreateInfo pipeline_layout_createinfo = {
	  .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  //For now, for our test, we do not have anything we need to initialise here
	  .setLayoutCount = 0,
	  .pSetLayouts = NULL,
	  .pushConstantRangeCount = 1,
	  .pPushConstantRanges = &mvp_push_constant_range
     };
	  
     vk_result = vkCreatePipelineLayout(vk_device, &pipeline_layout_createinfo, NULL, pipeline_layout);
     if (vk_result<0){
	  error_vulkan_message(vk_result, "create pipeline layout");
	  pthread_exit((void*)1);
     }
     
     time_message("Created pipeline layout");

     //Wait for info we need to initialise multiview (IPD) and attachment_descriptions (img_format)
     int64_t* img_format = in_struct->img_format;
     time_message("Waiting for image format info to be initialised...");
     //TODO: DISAMBIGUATE THIS!! Maybe put indicator of initialisation in wait_threads or something?
     while (*img_format == VK_FORMAT_UNDEFINED){
	  /*if(raise(SIGSTOP)){
	       fprintf(stderr, "Failed to raise signal!\n");
	       pthread_exit((void*)1);
	  }*/
	  pause();
     }
     time_message("Image format now available; continuing to create Vulkan pipelines");
     //We should probably use the same indicator for the other thing we are waiting for too,
     XrSession* xr_session_ptr = in_struct->xr_session_ptr;
     
     
     //This is where we do multiview
     //First create VkRenderPassMultiviewCreateInfo
     //TODO: Use VkRenderPassMultiviewCreateInfoKHR instead if we are on Vulkan 1.0 and need to use it as an extension
     //"There should be one subpass, and no subpass dependencies are needed because there's just 1 subpass" -- https://discord.com/channels/556527313823596604/760868127415336990/1006026704172617788
     uint32_t subpass_count = 1;

     //Variables which will be used outside of if scope
     //XrView xr_views[view_count];
     uint32_t view_masks[subpass_count];
     uint32_t dependency_count = 0;
     //pViewOffsets is a pointer to an array of dependencyCount view offsets, one for each dependency. If dependencyCount is zero, each dependency’s view offset is treated as zero. Each view offset controls which views in the source subpass the views in the destination subpass depend on.
     int32_t view_offsets[dependency_count];
     for (uint32_t i=0; i<dependency_count; i++){
	  view_offsets[i] = 0;
     }
     
     VkRenderPassMultiviewCreateInfo multiview_createinfo = {
	  .sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO,
	  .pNext = NULL
     };
     //Get reference space view, for multiview and to eventually use in our render loop
     XrSpace* reference_space_view_ptr = in_struct->reference_space_view_ptr;
     if (get_reference_space_view(xr_session_ptr, reference_space_view_ptr)){
	  fprintf(stderr, "Could not get reference space view");
	  pthread_exit((void*)1);
     }
     time_message("Retrieved reference_space_view");
     if (use_multiview){
	  //Get XR views

	  //First get current time for XrViewLocateInfo of xrLocateViews
	  struct timespec current_time;
	  if (clock_gettime(CLOCK_MONOTONIC, &current_time)){
	       perror("clock_gettime for xrConvertTimespecTimeToTimeKHR failed");
	       pthread_exit((void*)1);
	  }
	  XrTime current_xr_time;
	  xr_result = xrConvertTimespecTimeToTimeKHR(*xr_instance_ptr, &current_time, &current_xr_time);
	  if(XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "convert timespec to XrTime");
	       pthread_exit((void*)1);
	  }
     
	  time_message("Retrieved current XrTime");

	  //TODO: Remove this code and commented out XrView xr_views[view_count] from earlier
	  //Finally get the view offsets
	  /*struct XrViewLocateInfo view_locate_info = {
	       .type = XR_TYPE_VIEW_LOCATE_INFO,
	       .next = NULL,
	       .viewConfigurationType = vc_info->xr_vct,
	       .displayTime = current_xr_time,
	       .space = *reference_space_view_ptr
	  };
	  XrViewState xr_view_state = {
	       .type = XR_TYPE_VIEW_STATE
	  };
	  uint32_t view_count_output = view_count;
	  xr_result = xrLocateViews(*xr_session_ptr,
				    &view_locate_info,
				    &xr_view_state,
				    view_count_output,
				    &view_count_output,
				    xr_views);
	  //TODO: This error was not handled before. Check for other unhandled XrResults and VkResults
	  if (XR_FAILED(xr_result)){
	       error_openxr_message(xr_result, "get view and projection info");
	       pthread_exit((void*)1);
	  }


	  //Record view offsets
	  for (uint32_t i=0; i<view_count; i++){
	       view_offsets[i] = xr_views[i].pose.position.x;
	       //Wait, pose position is floating point?? But view_offsets is int32. Clearly this is not correct code!
	       fprintf(stderr, "View offset for view %d: %f\n", i, xr_views[i].pose.position.x);
	  }*/

	  //Link info to multiview_createinfo
	  
	  //I think this is just the sub-passes within each view?
	  //So no need for one for each view?
	  //Reference uses 1, so I will try it
	  multiview_createinfo.subpassCount = subpass_count;
	  //Create view masks and link them
	  for (uint32_t i=0; i<subpass_count; i++){
	       //Huh... should I have one subpass per render pass? TODO: Look for where multiview is used. Maybe there should be one multiview structure per render pass. 
	  }
	  multiview_createinfo.pViewMasks = view_masks;
	  //There are this many view offsets therefore it must be equivilent to view_count?
	  //dependency_count = view_count;
	  //NO: "There should be one subpass, and no subpass dependencies are needed because there's just 1 subpass" -- https://discord.com/channels/556527313823596604/760868127415336990/1006026704172617788
	  multiview_createinfo.dependencyCount = dependency_count;
	  //There is no OpenXR API to get IPD?!??
	  multiview_createinfo.pViewOffsets = view_offsets;
	  multiview_createinfo.correlationMaskCount = 0;
	  multiview_createinfo.pCorrelationMasks = NULL;
	  time_message("Set up multiview");
     }

     
     VkAttachmentDescription attachment_descriptions[view_count];

     for (int i=0; i<view_count; i++){
	  //TODO: Look up thi sVK_ATTACHMENT_DESCRIPTION_MAY_ALIAS_BIT thing.
	  attachment_descriptions[i].flags = 0;
	  attachment_descriptions[i].format = *img_format;
	  attachment_descriptions[i].samples = VK_SAMPLE_COUNT_1_BIT;
	  attachment_descriptions[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	  attachment_descriptions[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	  //TODO: Should this be VK_ATTACHMENT_*_OP_DONT_CARE? 
	  attachment_descriptions[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	  attachment_descriptions[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
	  //Reference hard-codes this
	  //And I know the image attachment hard-codes this
	  //So let's use it
	  //But...
	  //TODO: Do something other than hard-coding this
	  attachment_descriptions[i].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	  attachment_descriptions[i].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
     }
	  
     
     //Then create VkRenderPassCreateInfo with it in it!
     //uint32_t subpass_count is defined in MultiviewCreateInfo
     VkAttachmentReference color_attachment = {
	  .attachment = 0,
	  .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
     };
     VkSubpassDescription subpasses[subpass_count];
     for (uint32_t i=0; i<subpass_count; i++){
	  subpasses[i].flags = 0;
	  //VK_PIPELINE_BIND_POINT_GRAPHICS is 0,
	  //VK_PIPELINE_BIND_POINT_COMPUTE is 1,
	  //and this has other things like ray tracing too
	  subpasses[i].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	  //Attachments that are read from the shader
	  subpasses[i].inputAttachmentCount = 0;
	  subpasses[i].pInputAttachments = NULL;
	  //Color output attachments
	  //Think we have one of these?
	  subpasses[i].colorAttachmentCount = 1;
	  subpasses[i].pColorAttachments = &color_attachment;
	  //Attachments used for multisampling color attachments
	  subpasses[i].pResolveAttachments = NULL;
	  //Attachment for depth and stencil attachments
	  subpasses[i].pDepthStencilAttachment = NULL;
	  //Attachments that are not used by this subpass, but where the data must be preserved
	  subpasses[i].preserveAttachmentCount = 0;
	  subpasses[i].pPreserveAttachments = NULL;
     }
     VkRenderPassCreateInfo render_pass_createinfo = {
	  .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
	  .pNext = NULL,
	  .flags = 0,
	  //TODO: move .attachmentCount
	  .pAttachments = attachment_descriptions,
	  .subpassCount = 1,
	  .pSubpasses = &subpasses[0],
	  //TODO: Figure out what this does
	  //Answer for multiview:
	  //> There should be one subpass, and no subpass dependencies are needed because there's just 1 subpass
	  //-- https://discord.com/channels/556527313823596604/760868127415336990/1006026704172617788
	  .dependencyCount = dependency_count,
	  //TODO: If enable multiview, make this as dependencies
	  //Otherwise, fails with:
	  /*VUID-VkRenderPassCreateInfo-pDependencies-parameter(ERROR / SPEC): msgNum: -914873261 - Validation Error: [ VUID-VkRenderPassCreateInfo-pDependencies-parameter ] Object 0: handle = 0x561023e40f50, type = VK_OBJECT_TYPE_DEVICE; | MessageID = 0xc9782453 | vkCreateRenderPass: required parameter pCreateInfo->pDependencies specified as NULL. The Vulkan spec states: If dependencyCount is not 0, pDependencies must be a valid pointer to an array of dependencyCount valid VkSubpassDependency structures (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/html/vkspec.html#VUID-VkRenderPassCreateInfo-pDependencies-parameter)*/
	  .pDependencies = NULL
     };
     fprintf(stderr, "use_multiview: %d\n", use_multiview);
     if (use_multiview){
	  render_pass_createinfo.pNext = &multiview_createinfo;
     }

     /*VUID-VkFramebufferCreateInfo-attachmentCount-00876(ERROR / SPEC): msgNum: -732776389 - Validation Error: [ VUID-VkFramebufferCreateInfo-attachmentCount-00876 ] Object 0: handle = 0xf443490000000006, type = VK_OBJECT_TYPE_RENDER_PASS; | MessageID = 0xd452b83b | vkCreateFramebuffer(): VkFramebufferCreateInfo attachmentCount of 1 does not match attachmentCount of 2 of VkRenderPass 0xf443490000000006[] being used to create Framebuffer. The Vulkan spec states: attachmentCount must be equal to the attachment count specified in renderPass (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/html/vkspec.html#VUID-VkFramebufferCreateInfo-attachmentCount-00876)*/
     //and since each framebuffer requires a width and height
     //looks like (assuming we don't find some workaround by using scissors and such to use only part of a framebuffer for smaller view) we will need to create one render pass per image attachment!
     for (uint32_t i=0; i<pipelines_count; i++){
	  //PLACE 1 I AM WORKING
	  render_pass_createinfo.attachmentCount = vc_info->image_layers[i];
	  vk_result = vkCreateRenderPass(vk_device, &render_pass_createinfo, NULL, &render_passes[i]);
	  if (vk_result<0){
	       error_vulkan_message(vk_result, "create pipeline layout");
	       pthread_exit((void*)1);
	  }
     }

     time_message("Created render pass");
     *in_struct->render_passes_ready = 1;
     resume_wait_threads(in_struct->render_pass_wait_threads);
     time_message("Wakened threads for render pass");

     //Initialise VkPipeline(s)
     VkGraphicsPipelineCreateInfo pipeline_create_infos[pipelines_count];
     for (uint32_t i=0; i<pipelines_count; i++) {
	  pipeline_create_infos[i].sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	  pipeline_create_infos[i].pNext = NULL;
	  //Lots of flags here!
	  //Apparently one of the things we can specify relates to creating sub-pipelines too, which means that that is possible
	  //For now we will leave it at 0
	  pipeline_create_infos[i].flags = 0;
	  pipeline_create_infos[i].stageCount = shader_count;
	  pipeline_create_infos[i].pStages = shader_stages;
	  pipeline_create_infos[i].pVertexInputState = &vertex_input_state;
	  pipeline_create_infos[i].pInputAssemblyState = &input_assembly_state;
	  pipeline_create_infos[i].pTessellationState = NULL;
	  pipeline_create_infos[i].pViewportState = &viewport_state;
	  pipeline_create_infos[i].pRasterizationState = &rasterization_state;
	  pipeline_create_infos[i].pMultisampleState = &multisample_state;
	  pipeline_create_infos[i].pDepthStencilState = NULL;
	  pipeline_create_infos[i].pColorBlendState = &color_blend_state;
	  pipeline_create_infos[i].pDynamicState = &dynamic_state;
	  //TODO: Set all to suffix createinfo
	  pipeline_create_infos[i].layout = *pipeline_layout;
	  pipeline_create_infos[i].renderPass = render_passes[i];
	  //Todo: Should this be 0?
	  pipeline_create_infos[i].subpass = 0;
	  pipeline_create_infos[i].basePipelineHandle = VK_NULL_HANDLE;
	  pipeline_create_infos[i].basePipelineIndex = -1;
     }
     vkCreateGraphicsPipelines(vk_device, VK_NULL_HANDLE, pipelines_count, pipeline_create_infos, NULL, vk_pipelines);
     time_message("Created Vulkan graphics pipelines");
     
     //Free shaders ("A shader module **can** be destroyed while pipelines created using its shaders are still in use." -- https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/vkDestroyShaderModule.html)
     for (uint32_t i=0; i<shader_count; i++){
	  //Do not need to check return value as this returns void
	  vkDestroyShaderModule(vk_device, shader_modules[i], NULL);
     }
     time_message("Destroyed shader modules");
     //Can we free the pipeline layouts too?
     //Apparently they need to be destroyed and destroying the pipeline before that will error out
     //Wasn't clear that this even existed in the documentation until the error prompted me to search for it
     //vkDestroyPipelineLayout(vk_device, pipeline_layout, NULL);
     //time_message("Destroyed pipeline layout");
     //Indeed, there are some Valgrind errors when we try to do this

     pthread_exit((void*)0);
}


void destroy_render_passes(vk_device_wrapper* vk_wdevice, uint32_t count, VkRenderPass* render_passes){
     for (uint32_t i=0; i<count; i++){
	  vkDestroyRenderPass(vk_wdevice->vk_device, render_passes[i], NULL);
     }
}

//destroy_vk_pipelines() is by destroy_vulkan_wdevice
//TODO: Re-organise this

struct openxr_prepare {
     XrInstance *xr_instance;
     XrSystemId xr_system_id;
};

struct objects_to_close {
     uint32_t xr_instance_count;
     XrInstance* xr_instance;

     uint32_t xr_session_count;
     XrSession* xr_session;

     uint32_t xr_swapchains_wrapper_count;
     struct xr_swapchains_wrapper* xr_swapchains_wrapper;
     
     uint32_t vk_instance_count;
     VkInstance* vk_instance;

     uint32_t vk_device_wrapper_count;
     vk_device_wrapper* vk_device_wrapper;
};

struct objects_to_close global_closeobjs = {
     .xr_instance_count = 0,
     .xr_session_count = 0,
     .xr_swapchains_wrapper_count = 0,
     .vk_instance_count = 0,
     .vk_device_wrapper_count = 0
};

void stop_running(int sig){
     if (looping){
	  fprintf(stderr, "Will quit after this frame. \n");
	  looping = 0;
     } else {
	  fprintf(stderr, "Closing everything now! \n");
	  uint32_t i, count;
	  for (count = global_closeobjs.vk_device_wrapper_count,
		    i=0; i<count; i++){
	       destroy_vk_device_wrapper_command_pools(&global_closeobjs.vk_device_wrapper[i]);
	  }
	  for (count = global_closeobjs.xr_swapchains_wrapper_count,
		    i=0; i<count; i++)
	  {
	       destroy_openxr_swapchains(&global_closeobjs.xr_swapchains_wrapper[i]);
	       global_closeobjs.xr_swapchains_wrapper_count--;
	  }
	  for (count = global_closeobjs.xr_session_count,
		    i=0; i<count; i++)
	  {
	       close_openxr_session(&global_closeobjs.xr_session[i]);
	       destroy_openxr_session(&global_closeobjs.xr_session[i]);
	       global_closeobjs.xr_session_count--;
	  }
	  for (count = global_closeobjs.vk_device_wrapper_count,
		    i=0; i<count; i++)
	  {
	       destroy_vulkan_wdevice(&global_closeobjs.vk_device_wrapper[i]);
	       global_closeobjs.vk_device_wrapper_count--;
	  }
	  for (count = global_closeobjs.vk_instance_count,
		    i=0; i<count; i++)
	  {
	       destroy_vulkan_instance(&global_closeobjs.vk_instance[i]);
	       global_closeobjs.vk_instance_count--;
	  }
	  for (count = global_closeobjs.xr_instance_count,
		    i=0; i<count; i++){
	       destroy_openxr_instance(&global_closeobjs.xr_instance[i]);
	       global_closeobjs.xr_instance_count--;
	  }
     }
}

//TODO: Thread structure
//Main thread: Launches other threads, then does main logic
//Thread 1: Initialises everything
//Thread 2: Initialises things that can be done in parallel, like shaders
//Thread 3: Renderer

//TODO: ENABLE MULTIVIEW EXTENSION!!!
//Probably very useful for VR as it was intended for it!

int main (int argc, char **argv) {
     // Timing
     // How fast does each function take?
     start_time_get_failed = clock_gettime(CLOCK_MONOTONIC, &start_time);
     if (start_time_get_failed){
	  perror("clock_gettime failed");
     }

     int function_return;
     
     //Set global program name
     global_program_name = PROGRAM_NAME;
     //global_program_version = PROGRAM_VERSION;
     //global_engine_name = ENGINE_NAME;
     //global_engine_version = ENGINE_VERSION;

     unsigned char multiview_override = 1;

     //These go at the beginning so we can run our functions which wait for them to be initialised immediately
     XrInstance xr_instance = XR_NULL_HANDLE;
     view_configuration_info vc_info;
     vc_info.initialised = 0;
     //TODO: Rename to vk_wdevice globally
     vk_device_wrapper vk_device_wrapper = {
	  .phys_device = VK_NULL_HANDLE,
	  .vk_device = VK_NULL_HANDLE,
	  .vk_device_initialised = 0,
	  .vk_pipeline_count = 0,
	  .vk_pipelines = NULL,
	  .vk_command_pool_wrapper_count = 0,
	  .cmd_pool_wrapper = NULL
     };
     XrSession xr_session;
     int64_t img_format = VK_FORMAT_UNDEFINED;
     //Output variables
     XrSpace reference_space_view;
     VkPipelineLayout pipeline_layout;
     VkRenderPass* vk_render_passes_ptr;
     VkPipeline* vk_pipelines_ptr = NULL;

     //Our own thread
     pthread_t self_pthread = pthread_self();
     //render_pass_wait_threads
     unsigned char render_passes_ready = 0;
     wait_threads render_pass_wait_threads = {
	  .count = 1,
	  .threads = &self_pthread
     };

     //Start threads to load resources
     pthread_t create_graphics_pipeline_pthread;

     //Cannot be split into a seperate function that deallocates this array without using malloc to create it
     //Because then all the variables are deleted before our function can read them :P
     struct create_graphics_pipeline_thread create_graphics_pipeline_struct = {
	  .xr_instance_ptr = &xr_instance,
	  .vc_info = &vc_info,
	  .vk_wdevice_ptr = &vk_device_wrapper,
	  .pipeline_layout = &pipeline_layout,
	  .xr_session_ptr = &xr_session,
	  .img_format = &img_format,
	  .reference_space_view_ptr = &reference_space_view,
	  .render_pass_wait_threads = &render_pass_wait_threads,
	  .render_passes_ready = &render_passes_ready,
	  .vk_render_passes_ptr_ptr = &vk_render_passes_ptr,
	  .vk_pipelines_ptr_ptr = &vk_pipelines_ptr
     };
     //So we can use SIGUSR1 to restart the thread without killing it
     signal(SIGUSR1, wake_handler);
     int return_value = pthread_create(&create_graphics_pipeline_pthread, NULL,
				       &create_graphics_pipeline_thread,
				       (void *)&create_graphics_pipeline_struct);
     if (return_value){
	  fprintf(stderr, "Error: Unable to create thread due to error %d", return_value);
	  return 1;
     }
     
     time_message("Created graphics pipeline creation thread");
     //Put them in structs
     //Maybe doing this right after initialisation saves a tiny fraction of time? 
     //Todo: Move this (vc_info_wait_threads way down to right before view count is initialised
     wait_threads vc_info_wait_threads = {
	  .count = 1,
	  .threads = &create_graphics_pipeline_pthread
     };
     
     wait_threads device_wait_threads = {
	  .count = 1,
	  .threads = &create_graphics_pipeline_pthread
     };

     wait_threads session_format_wait_threads = {
	  .count = 1,
	  .threads = &create_graphics_pipeline_pthread
     };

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
     global_closeobjs.xr_instance = &xr_instance;
     global_closeobjs.xr_instance_count = 1;
     //Also initialise our signal handling right before creating the first object that needs to be freed
     //TODO: Change to sigaction to be more portable
     //TODO: Make thread-sensative
     signal(SIGINT, stop_running);
     signal(SIGTERM, stop_running);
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


     //All of this takes less than a millisecond, so I'm guessing it's extremely simple
     //Maybe even more simple than waking threads
     //So we are doing this in the main thread instead of doing a complicated system for it
     
     //Get view configuration type
     if (get_openxr_view_configuration_type(&xr_instance, &xr_system_id, &(vc_info.xr_vct))){
	  fprintf(stderr, "Could not get OpenXR view configuration type.\n");
	  fprintf(stderr, "Falling back to XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO (%d)", XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
	  vc_info.xr_vct = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
     } else {
	  time_message("OpenXR view configuration type set");
     }

     //Get number of views
     XrResult xr_result = xrEnumerateViewConfigurationViews(xr_instance, xr_system_id, vc_info.xr_vct, 0, &(vc_info.view_count), NULL);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get view configuration view count");
	  return 1;
     }
     //Allocate and fill
     XrViewConfigurationView vcv_array[vc_info.view_count];
     vc_info.vcvs = vcv_array;
     xr_result = xrEnumerateViewConfigurationViews(xr_instance, xr_system_id, vc_info.xr_vct,
						   vc_info.view_count, &(vc_info.view_count),
						   vc_info.vcvs);
     if (XR_FAILED(xr_result)){
	  error_openxr_message(xr_result, "get view configuration views");
	  return 1;
     }
     time_message("Retrieved view configuration views");

     
     if (multiview_override != 0){
	  get_multiview_image_count(&vc_info);
     } else {
	  vc_info.image_count = vc_info.view_count;
     }
     imgsize img_sizes_array[vc_info.image_count];
     vc_info.image_sizes = img_sizes_array;
     uint32_t image_layercount_array[vc_info.image_count];
     vc_info.image_layers = image_layercount_array;
     
     if (multiview_override != 0){
	  fill_multiview_image_counts(&vc_info);
     } else {
	  one_fill_vcinfo_image_counts(&vc_info);
     }

     vc_info_init_use_multiview(&vc_info);

     if (vc_info.use_multiview){
	  time_message("vc_info using multiview");
     } else {
	  time_message("vc_info is set to not use multiview");
     }
     

     //TODO: What a mess of variables
     //Fix inconsistency between location of vk_pipelines for pipeline creation thread and vk_pipeline_coun
     VkPipeline vk_pipelines[vc_info.image_count];
     {
	  //PLACE 3 I AM WORKING
	  uint32_t pipeline_count = vc_info.image_count;
	  for (uint32_t i=0; i<pipeline_count; i++){
	       vk_pipelines[i] = VK_NULL_HANDLE;
	  }
     }
     vk_device_wrapper.vk_pipelines = vk_pipelines_ptr = vk_pipelines;
     //Test: Does this fix the error where vkCmdBindPipeline does not work
     //vk_pipelines_ptr = vk_pipelines;
     //vk_device_wrapper.vk_pipelines = vk_pipelines_ptr;
     //No, it does not
     vk_device_wrapper.vk_pipeline_count = vc_info.image_count;

     //Render passes
     //Todo? Support multiple. See that thread that makes the pipelines for more info.
     VkRenderPass vk_render_passes[vc_info.image_count];
     vk_render_passes_ptr = vk_render_passes;
     
     vc_info.initialised = 1;
     time_message("View configuration info retrieved");
     resume_wait_threads(&vc_info_wait_threads);
     time_message("Wakened threads waiting for view configuration info");

     // Initialise Vulkan
     VkInstance vk_instance;
     global_closeobjs.vk_instance = &vk_instance;
     global_closeobjs.vk_instance_count = 1;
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

     global_closeobjs.vk_device_wrapper = &vk_device_wrapper;
     global_closeobjs.vk_device_wrapper_count = 1;
     if (create_vulkan_device(&xr_instance, &xr_system_id,
			      &vk_instance,  &vk_phys_device, &vk_layers,
			      &device_wait_threads, &vk_device_wrapper)){
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Vulkan device created");
     }
     
     
     //"Subsequently a call is made to create buffers into which the application will render one or more views using the appropriate graphics APIs for the platform. "
     //create_openxr_buffers();
     // Except... uh... the swapchains need to be created AFTER the session is made, since they require a session to create them. I think this introduction must be out of order
     
     
     //"Finally calls are made to create a session and begin the application’s XR rendering loop."
     global_closeobjs.xr_session = &xr_session;
     global_closeobjs.xr_session_count = 1;
     if(initialise_openxr_vk_session(&xr_instance, &xr_system_id,
				  &vk_instance, &vk_phys_device,
				  &vk_device_wrapper,
				  &xr_session)){
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR session created");
     }

     if(begin_openxr_session(&xr_session, vc_info.xr_vct)){
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR session initiated");
     }

     //Get supported image format
     if (predef_select_openxr_format(&xr_session, &img_format)){
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Selected graphics format");
     }

     resume_wait_threads(&session_format_wait_threads);
     time_message("Wakened threads waiting for view configuration info");

     //TODO: Move both of these to graphics pipeline init thread
     //Create command pool
     vk_command_pool_wrapper vk_cmd_pool_wrap;
     global_closeobjs.vk_device_wrapper[0].cmd_pool_wrapper = &vk_cmd_pool_wrap;
     global_closeobjs.vk_device_wrapper[0].vk_command_pool_wrapper_count = 1;
     if (create_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap)){
	  fprintf(stderr, "Failed to create Vulkan command pool");
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Created Vulkan command pool");
     }
     //Create main command buffer
     VkCommandBuffer vk_cmd_buf_arr[1];
     vk_cmd_pool_wrap.cmd_buf = vk_cmd_buf_arr;
     vk_cmd_pool_wrap.cmd_buf_count = 1;
     if (allocate_vk_command_buffers_gpu(vk_device_wrapper.vk_device, &vk_cmd_pool_wrap,
					 0, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1)){
	  fprintf(stderr, "Failed to allocate GPU command buffer");
	  //TODO: Do I need to `destroy_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap);`?
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Allocated GPU command buffer");
     }

     //Wait until the pipeline creation thread initialises the render passes
     while (!render_passes_ready){
	  pause();
     }

     struct xr_swapchains_wrapper xr_swapchains;
     global_closeobjs.xr_swapchains_wrapper = &xr_swapchains;
     global_closeobjs.xr_swapchains_wrapper_count = 1;
     function_return = init_xr_vk_swapchains(&xr_instance, &xr_system_id, &xr_session, &vk_device_wrapper, &vc_info, img_format, vk_render_passes, 0, &xr_swapchains);
     //function_return = init_xr_vk_swapchains_static(&xr_instance, &xr_system_id, &xr_session, &vk_device_wrapper, &vc_info, img_format, vk_render_passes, &xr_swapchains);
     if(function_return){
	  if (function_return>1){
	       //If the value is 2 or higher, it means our swapchain wrapper was allocated, and therefore must be freed
	       //We will also close any swapchains which were successfully opened in case one was successful, but another was not
	       destroy_openxr_swapchains(&xr_swapchains);
	  }
	  destroy_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap);
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("OpenXR swapchain initialised");
     }

     //Join pipeline creation thread
     void* pthread_retval;
     pthread_join(create_graphics_pipeline_pthread, &pthread_retval);
     if ((int)(uintptr_t)pthread_retval){
	  fprintf(stderr, "create_graphics_pipeline thread returned failure! Exiting unsuccessfully.\n");
	  destroy_render_passes(&vk_device_wrapper, 1, vk_render_passes);
	  destroy_openxr_swapchains(&xr_swapchains);
	  destroy_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap);
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     } else {
	  time_message("Joined create_graphics_pipeline thread");
     }
     
     struct time_wrapper frame_time;
     frame_time.time_get_failed = 0;
     init_time_wrapper(&frame_time);

     vk_framewait framewait[1];
     init_vk_framewait(&vk_device_wrapper, &framewait[0]);
     if(render_coltriangle_loop(&xr_session,
			        vc_info.xr_vct, &reference_space_view,
			        &frame_time,//TODO: Selection of which buffer to use from array
				&vk_device_wrapper, vk_cmd_buf_arr[0],
				//Remember: swapchains->count pipelines
				//TODO: Oh dear oh dear please unify this count being in 3 places at once!
				vk_pipelines_ptr, &pipeline_layout, &xr_swapchains, vk_render_passes, &framewait[0])){
	  fprintf(stderr, "render_coltriangle_loop() failed!");
	  vkDestroyPipelineLayout(vk_device_wrapper.vk_device, pipeline_layout, NULL);
	  destroy_render_passes(&vk_device_wrapper, 1, vk_render_passes);
	  destroy_vk_framewait(&vk_device_wrapper, &framewait[0]);
	  destroy_openxr_swapchains(&xr_swapchains);
	  destroy_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap);
	  close_openxr_session(&xr_session);
	  destroy_openxr_session(&xr_session);
	  destroy_vulkan_wdevice(&vk_device_wrapper);
	  destroy_vulkan_instance(&vk_instance);
	  destroy_openxr_instance(&xr_instance);
	  exit(EXIT_FAILURE);
     }

     // Clean up
     vkDestroyPipelineLayout(vk_device_wrapper.vk_device, pipeline_layout, NULL);
     destroy_render_passes(&vk_device_wrapper, 1, vk_render_passes);
     destroy_vk_framewait(&vk_device_wrapper, &framewait[0]);
     destroy_openxr_swapchains(&xr_swapchains);
     destroy_vk_command_pool(&vk_device_wrapper, &vk_cmd_pool_wrap);
     close_openxr_session(&xr_session);
     destroy_openxr_session(&xr_session);
     destroy_vulkan_wdevice(&vk_device_wrapper);
     destroy_vulkan_instance(&vk_instance);
     destroy_openxr_instance(&xr_instance);
}
