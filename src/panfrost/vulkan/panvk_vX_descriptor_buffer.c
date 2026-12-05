/*
 * Copyright © 2026 Arm Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "genxml/gen_macros.h"

#include "panvk_buffer.h"
#include "panvk_cmd_alloc.h"
#include "panvk_cmd_buffer.h"
#include "panvk_cmd_desc_state.h"
#include "panvk_entrypoints.h"
#include "panvk_sampler.h"

VKAPI_ATTR void VKAPI_CALL
panvk_per_arch(GetDescriptorSetLayoutSizeEXT)(VkDevice _device,
                                              VkDescriptorSetLayout _layout,
                                              VkDeviceSize *pSize)
{
   VK_FROM_HANDLE(panvk_descriptor_set_layout, layout, _layout);
   *pSize = layout->desc_count * PANVK_DESCRIPTOR_SIZE;
}

VKAPI_ATTR void VKAPI_CALL
panvk_per_arch(GetDescriptorSetLayoutBindingOffsetEXT)(
   VkDevice _device, VkDescriptorSetLayout _layout, uint32_t binding,
   VkDeviceSize *pOffset)
{
   VK_FROM_HANDLE(panvk_descriptor_set_layout, layout, _layout);
   assert(binding < layout->binding_count);

   const uint32_t index = layout->bindings[binding].desc_idx;
   *pOffset = index * PANVK_DESCRIPTOR_SIZE;
}

#if PAN_ARCH >= 9

static void
write_buffer_descriptor(const VkDeviceAddressRangeEXT *range, VkFormat format,
                        bool is_storage, bool is_texel, void *destination)
{
   if (range == NULL || range->address == 0 || range->size == 0) {
      struct mali_null_descriptor_packed nulldesc;
      pan_pack(&nulldesc, NULL_DESCRIPTOR, cfg)
         ;
      memcpy(destination, &nulldesc, PANVK_DESCRIPTOR_SIZE);
      return;
   }

   uint64_t buffer_size = align(range->size, is_storage ? 4 : 16);
   uint32_t stride = 0;

   enum mali_buffer_type buffer_type = MALI_BUFFER_TYPE_SIMPLE;
   struct MALI_INTERNAL_CONVERSION conv = {0};

   if (is_texel) {
      conv = (struct MALI_INTERNAL_CONVERSION){
         .memory_format =
            GENX(pan_format_from_pipe_format)(vk_format_to_pipe_format(format))
               ->hw,
         .raw = false,
      };
      stride = util_format_get_blocksize(vk_format_to_pipe_format(format));
      buffer_type = MALI_BUFFER_TYPE_STRUCTURE;
      buffer_size = range->size;
   }

   struct mali_buffer_packed buffer;
   pan_pack(&buffer, BUFFER, cfg) {
      cfg.buffer_type = buffer_type;
      cfg.address = range->address;

#if PAN_ARCH >= 11
      cfg.size = buffer_size & BITFIELD_MASK(32);
      cfg.size_hi = buffer_size >> 32;
#else
      cfg.size = buffer_size;
#endif

      cfg.conversion = conv;
      cfg.stride = stride;
   }
   memcpy(destination, &buffer, PANVK_DESCRIPTOR_SIZE);
}

VKAPI_ATTR void VKAPI_CALL
panvk_per_arch(GetDescriptorEXT)(VkDevice _device,
                                 const VkDescriptorGetInfoEXT *pCreateInfo,
                                 size_t size, void *pDescriptor)
{
   /* note: pDescriptor might not have the required alignment for a direct cast
    * to packed descriptor types, so we pack on stack and copy instead. */

   const VkDescriptorAddressInfoEXT *buffer_info = NULL;
   const VkDescriptorImageInfo *image_info = NULL;
   const VkSampler *sampler_info = NULL;

   bool is_texel_buffer = false;
   bool is_storage = false;

   switch (pCreateInfo->type) {
   case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
      buffer_info = pCreateInfo->data.pUniformTexelBuffer;
      is_texel_buffer = true;
      break;
   case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
      buffer_info = pCreateInfo->data.pStorageTexelBuffer;
      is_texel_buffer = true;
      is_storage = true;
      break;
   case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
      buffer_info = pCreateInfo->data.pUniformBuffer;
      break;
   case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
      buffer_info = pCreateInfo->data.pStorageBuffer;
      is_storage = true;
      break;
   case VK_DESCRIPTOR_TYPE_SAMPLER:
      sampler_info = pCreateInfo->data.pSampler;
      break;
   case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
      image_info = pCreateInfo->data.pCombinedImageSampler;
      break;
   case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
      image_info = pCreateInfo->data.pSampledImage;
      break;
   case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      image_info = pCreateInfo->data.pStorageImage;
      is_storage = true;
      break;
   case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
      image_info = pCreateInfo->data.pInputAttachmentImage;
      break;
   default:
      break;
   }

   if (sampler_info) {
      VK_FROM_HANDLE(panvk_sampler, sampler, *sampler_info);
      /* multi-descriptor samplers are only used with separate_reconstruction
       * ycbcr, which requires CombinedImageSampler. */
      assert(size == PANVK_DESCRIPTOR_SIZE && sampler->desc_count == 1);
      memcpy(pDescriptor, sampler->descs, PANVK_DESCRIPTOR_SIZE);
   } else if (image_info) {
      VK_FROM_HANDLE(panvk_image_view, view, image_info->imageView);
      uint32_t tex_size = PANVK_DESCRIPTOR_SIZE;

      if (image_info->imageView) {
         tex_size *= panvk_image_get_tex_count(PAN_ARCH, view->vk.view_format);
         assert(size >= tex_size);
         if (is_storage)
            memcpy(pDescriptor, &view->descs.storage_tex, PANVK_DESCRIPTOR_SIZE);
         else
            memcpy(pDescriptor, view->descs.tex, tex_size);
      } else {
         struct mali_null_descriptor_packed nulldesc;
         pan_pack(&nulldesc, NULL_DESCRIPTOR, cfg)
            ;
         memcpy(pDescriptor, &nulldesc, PANVK_DESCRIPTOR_SIZE);
      }

      if (image_info->sampler &&
          pCreateInfo->type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
         VK_FROM_HANDLE(panvk_sampler, sampler, image_info->sampler);
         assert(size == tex_size * 2);
         memcpy((pDescriptor + tex_size), sampler->descs,
                sampler->desc_count * PANVK_DESCRIPTOR_SIZE);
      }
   } else if (buffer_info && buffer_info->address != 0) {
      assert(size == PANVK_DESCRIPTOR_SIZE);
      VkDeviceAddressRangeEXT range = {
         .address = buffer_info->address,
         .size = buffer_info->range,
      };
      write_buffer_descriptor(&range, buffer_info->format, is_storage,
                              is_texel_buffer, pDescriptor);
   } else {
      struct mali_null_descriptor_packed nulldesc;
      pan_pack(&nulldesc, NULL_DESCRIPTOR, cfg)
         ;
      memcpy(pDescriptor, &nulldesc, PANVK_DESCRIPTOR_SIZE);
   }
}

static VkResult
write_image_descriptor(VkDevice _device,
                       const VkImageDescriptorInfoEXT *image_info,
                       bool is_storage, void *destination)
{
   if (image_info == NULL || image_info->pView == NULL ||
       image_info->pView->image == VK_NULL_HANDLE) {
      memset(destination, 0, PANVK_DESCRIPTOR_SIZE);
      return VK_SUCCESS;
   }

   VK_FROM_HANDLE(panvk_image, image, image_info->pView->image);
   struct panvk_image_view *view = NULL;

   VkResult result = panvk_per_arch(image_get_cached_view)(
      _device, image, image_info->pView, &view);
   if (result != VK_SUCCESS)
      return result;

   assert(view);

   if (is_storage)
      memcpy(destination, &view->descs.storage_tex, PANVK_DESCRIPTOR_SIZE);
   else {
      uint32_t desc_count =
         panvk_image_get_tex_count(PAN_ARCH, view->vk.view_format);
      memcpy(destination, view->descs.tex, desc_count * PANVK_DESCRIPTOR_SIZE);
   }

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_per_arch(WriteResourceDescriptorsEXT)(
   VkDevice device, uint32_t resourceCount,
   const VkResourceDescriptorInfoEXT *pResources,
   const VkHostAddressRangeEXT *pDescriptors)
{
   /* note: pDescriptors might not have the required alignment for direct casts
    * to packed descriptor types, so we pack on stack and copy instead. */

   VkResult result = VK_SUCCESS;
   for (unsigned r = 0; r < resourceCount; r++) {
      switch (pResources[r].type) {
      case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
         write_buffer_descriptor(pResources[r].data.pAddressRange,
                                 VK_FORMAT_UNDEFINED, false, false,
                                 pDescriptors[r].address);
         break;
      case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
         write_buffer_descriptor(pResources[r].data.pAddressRange,
                                 VK_FORMAT_UNDEFINED, true, false,
                                 pDescriptors[r].address);
         break;
      case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
      case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: {
         const VkFormat texel_buf_format =
            pResources[r].data.pTexelBuffer
               ? pResources[r].data.pTexelBuffer->format
               : VK_FORMAT_UNDEFINED;
         const VkDeviceAddressRangeEXT *addrange =
            pResources[r].data.pTexelBuffer
               ? &pResources[r].data.pTexelBuffer->addressRange
               : 0;
         write_buffer_descriptor(
            addrange, texel_buf_format,
            pResources[r].type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, true,
            pDescriptors[r].address);
         break;
      }
      case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
         result = write_image_descriptor(device, pResources[r].data.pImage,
                                         true, pDescriptors[r].address);
         break;
      case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
      case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
         result = write_image_descriptor(device, pResources[r].data.pImage,
                                         false, pDescriptors[r].address);
         break;
      default:
         result = VK_ERROR_UNKNOWN;
         UNREACHABLE("unsupported descriptor type");
      }

      /* bail on failure */
      if (result != VK_SUCCESS)
         break;
   }

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_per_arch(WriteSamplerDescriptorsEXT)(
   VkDevice _device, uint32_t samplerCount,
   const VkSamplerCreateInfo *pSamplers,
   const VkHostAddressRangeEXT *pDescriptors)
{
   /* note: we don't have to worry about ycbcr here. (11204) */
   for (unsigned s = 0; s < samplerCount; s++) {
      struct vk_sampler_state sampler_state;
      struct mali_sampler_packed packed;
      vk_sampler_state_init(&sampler_state, &pSamplers[s]);
      panvk_per_arch(sampler_fill_desc_from_state)(&packed, &sampler_state,
                                                   false);
      memcpy(pDescriptors[s].address, &packed, PANVK_DESCRIPTOR_SIZE);
   }

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_per_arch(GetImageOpaqueCaptureDataEXT)(VkDevice device,
                                             uint32_t imageCount,
                                             const VkImage *pImages,
                                             VkHostAddressRangeEXT *pDatas)
{
   return VK_ERROR_FEATURE_NOT_PRESENT;
}

#endif /* PAN_ARCH >= 9 */
