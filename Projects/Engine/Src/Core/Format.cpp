#include "PreCompiled.h"
#include "Format.h"

uint32 RS::GetChannelCountFromFormat(Format format)
{
    switch (format)
    {
    case Format::RGBA32_TYPELESS:
    case Format::RGBA32_FLOAT:
    case Format::RGBA32_UINT:
    case Format::RGBA32_SINT:
    case Format::RGBA16_TYPELESS:
    case Format::RGBA16_FLOAT:
    case Format::RGBA16_UNORM:
    case Format::RGBA16_SNORM:
    case Format::RGBA16_UINT:
    case Format::RGBA16_SINT:
    case Format::RGBA8_TYPELESS:
    case Format::RGBA8_UNORM:
    case Format::RGBA8_UNORM_SRGB:
    case Format::RGBA8_UINT:
    case Format::RGBA8_SNORM:
    case Format::RGBA8_SINT:
    case Format::RGB10A2_TYPELESS:
    case Format::RGB10A2_UNORM:
    case Format::RGB10A2_UINT:
    case Format::BGRA8_UNORM:
    case Format::BGRA8_UNORM_SRGB:
    case Format::BC1_UNORM:
    case Format::BC1_UNORM_SRGB:
    case Format::BC2_UNORM:
    case Format::BC2_UNORM_SRGB:
    case Format::BC3_UNORM:
    case Format::BC3_UNORM_SRGB:
    case Format::BC7_UNORM:
    case Format::BC7_UNORM_SRGB:
        return 4;
    case Format::RGB32_TYPELESS:
    case Format::RGB32_FLOAT:
    case Format::RGB32_UINT:
    case Format::RGB32_SINT:
    case Format::RG11B10_FLOAT:
    case Format::BC6H_UF16:
    case Format::BC6H_SF16:
        return 3;
    case Format::RG32_TYPELESS:
    case Format::RG32_FLOAT:
    case Format::RG32_UINT:
    case Format::RG32_SINT:
    case Format::RG16_TYPELESS:
    case Format::RG16_FLOAT:
    case Format::RG16_UNORM:
    case Format::RG16_SNORM:
    case Format::RG16_UINT:
    case Format::RG16_SINT:
    case Format::RG8_TYPELESS:
    case Format::RG8_UNORM:
    case Format::RG8_UINT:
    case Format::RG8_SNORM:
    case Format::RG8_SINT:
    case Format::D24_UNORM_S8_UINT:
    case Format::D32_FLOAT_S8X24_UINT:
    case Format::BC5_UNORM:
    case Format::BC5_SNORM:
        return 2;
    case Format::R32_TYPELESS:
    case Format::R32_FLOAT:
    case Format::D32_FLOAT:
    case Format::R32_UINT:
    case Format::R32_SINT:
    case Format::R16_TYPELESS:
    case Format::R16_FLOAT:
    case Format::D16_UNORM:
    case Format::R16_UNORM:
    case Format::R16_SNORM:
    case Format::R16_UINT:
    case Format::R16_SINT:
    case Format::R8_TYPELESS:
    case Format::R8_UNORM:
    case Format::R8_UINT:
    case Format::R8_SNORM:
    case Format::R8_SINT:
    case Format::BC4_UNORM:
    case Format::BC4_SNORM:
        return 1;
    default:
        RS_ASSERT(false, "Cannot get number of channels from this format. Format: {} ({})", ToString(format), (uint32)format);
        break;
    }
    return 0;
}

RS::FormatInfo RS::GetFormatInfo(Format format)
{
    RS_ASSERT(format != Format::UNKNOWN, "Cannot get format info of an UNKNOWN format!");
    RS_ASSERT(!IsCompressedFormat(format), "GetFormatInfo does not support block compressed formats. Format: {}", ToString(format));

    auto CreateFormatIinfo = [](uint32 channelCount, uint32 bitDepth, FormatType formatType)->FormatInfo
        {
            FormatInfo info;
            info.channelCount = channelCount;
            info.bitDepth = bitDepth;
            info.formatType = formatType;
            return info;
        };

    switch (format)
    {
    case Format::RGBA32_TYPELESS:           return CreateFormatIinfo(4, 32, FormatType::TYPELESS);
    case Format::RGBA32_FLOAT:              return CreateFormatIinfo(4, 32, FormatType::FLOAT);
    case Format::RGBA32_UINT:               return CreateFormatIinfo(4, 32, FormatType::UINT);
    case Format::RGBA32_SINT:               return CreateFormatIinfo(4, 32, FormatType::SINT);
    case Format::RGBA16_TYPELESS:           return CreateFormatIinfo(4, 16, FormatType::TYPELESS);
    case Format::RGBA16_FLOAT:              return CreateFormatIinfo(4, 16, FormatType::FLOAT);
    case Format::RGBA16_UNORM:              return CreateFormatIinfo(4, 16, FormatType::UNORM);
    case Format::RGBA16_SNORM:              return CreateFormatIinfo(4, 16, FormatType::SNORM);
    case Format::RGBA16_UINT:               return CreateFormatIinfo(4, 16, FormatType::UINT);
    case Format::RGBA16_SINT:               return CreateFormatIinfo(4, 16, FormatType::SINT);
    case Format::RGB10A2_TYPELESS:          return CreateFormatIinfo(4, 10, FormatType::TYPELESS);
    case Format::RGB10A2_UNORM:             return CreateFormatIinfo(4, 10, FormatType::UNORM);
    case Format::RGB10A2_UINT:              return CreateFormatIinfo(4, 10, FormatType::UINT);
    case Format::RGBA8_TYPELESS:            return CreateFormatIinfo(4, 8, FormatType::TYPELESS);
    case Format::RGBA8_UNORM:               return CreateFormatIinfo(4, 8, FormatType::UNORM);
    case Format::RGBA8_UNORM_SRGB:          return CreateFormatIinfo(4, 8, FormatType::UNORM_SRGB);
    case Format::RGBA8_UINT:                return CreateFormatIinfo(4, 8, FormatType::UINT);
    case Format::RGBA8_SNORM:               return CreateFormatIinfo(4, 8, FormatType::SNORM);
    case Format::RGBA8_SINT:                return CreateFormatIinfo(4, 8, FormatType::SINT);
    case Format::BGRA8_UNORM:               return CreateFormatIinfo(4, 8, FormatType::UNORM);
    case Format::BGRA8_UNORM_SRGB:          return CreateFormatIinfo(4, 8, FormatType::UNORM_SRGB);

    case Format::RGB32_TYPELESS:            return CreateFormatIinfo(3, 32, FormatType::TYPELESS);
    case Format::RGB32_FLOAT:               return CreateFormatIinfo(3, 32, FormatType::FLOAT);
    case Format::RGB32_UINT:                return CreateFormatIinfo(3, 32, FormatType::UINT);
    case Format::RGB32_SINT:                return CreateFormatIinfo(3, 32, FormatType::SINT);
    case Format::RG11B10_FLOAT:             return CreateFormatIinfo(3, 11, FormatType::FLOAT);

    case Format::RG32_TYPELESS:             return CreateFormatIinfo(2, 32, FormatType::TYPELESS);
    case Format::RG32_FLOAT:                return CreateFormatIinfo(2, 32, FormatType::FLOAT);
    case Format::RG32_UINT:                 return CreateFormatIinfo(2, 32, FormatType::UINT);
    case Format::RG32_SINT:                 return CreateFormatIinfo(2, 32, FormatType::SINT);
    case Format::RG16_TYPELESS:             return CreateFormatIinfo(2, 16, FormatType::TYPELESS);
    case Format::RG16_FLOAT:                return CreateFormatIinfo(2, 16, FormatType::FLOAT);
    case Format::RG16_UNORM:                return CreateFormatIinfo(2, 16, FormatType::UNORM);
    case Format::RG16_SNORM:                return CreateFormatIinfo(2, 16, FormatType::SNORM);
    case Format::RG16_UINT:                 return CreateFormatIinfo(2, 16, FormatType::UINT);
    case Format::RG16_SINT:                 return CreateFormatIinfo(2, 16, FormatType::SINT);
    case Format::D24_UNORM_S8_UINT:         return CreateFormatIinfo(2, 24, FormatType::DEPTH_STENCIL);
    case Format::D32_FLOAT_S8X24_UINT:      return CreateFormatIinfo(2, 32, FormatType::DEPTH_STENCIL);
    case Format::RG8_TYPELESS:              return CreateFormatIinfo(2, 8, FormatType::TYPELESS);
    case Format::RG8_UNORM:                 return CreateFormatIinfo(2, 8, FormatType::UNORM);
    case Format::RG8_UINT:                  return CreateFormatIinfo(2, 8, FormatType::UINT);
    case Format::RG8_SNORM:                 return CreateFormatIinfo(2, 8, FormatType::SNORM);
    case Format::RG8_SINT:                  return CreateFormatIinfo(2, 8, FormatType::SINT);

    case Format::R32_TYPELESS:              return CreateFormatIinfo(1, 32, FormatType::TYPELESS);
    case Format::R32_FLOAT:                 return CreateFormatIinfo(1, 32, FormatType::FLOAT);
    case Format::D32_FLOAT:                 return CreateFormatIinfo(1, 32, FormatType::DEPTH_STENCIL);
    case Format::R32_UINT:                  return CreateFormatIinfo(1, 32, FormatType::UINT);
    case Format::R32_SINT:                  return CreateFormatIinfo(1, 32, FormatType::SINT);
    case Format::R16_TYPELESS:              return CreateFormatIinfo(1, 16, FormatType::TYPELESS);
    case Format::R16_FLOAT:                 return CreateFormatIinfo(1, 16, FormatType::FLOAT);
    case Format::R16_UNORM:                 return CreateFormatIinfo(1, 16, FormatType::UNORM);
    case Format::D16_UNORM:                 return CreateFormatIinfo(1, 16, FormatType::DEPTH_STENCIL);
    case Format::R16_SNORM:                 return CreateFormatIinfo(1, 16, FormatType::SNORM);
    case Format::R16_UINT:                  return CreateFormatIinfo(1, 16, FormatType::UINT);
    case Format::R16_SINT:                  return CreateFormatIinfo(1, 16, FormatType::SINT);
    case Format::R8_TYPELESS:               return CreateFormatIinfo(1, 8, FormatType::TYPELESS);
    case Format::R8_UNORM:                  return CreateFormatIinfo(1, 8, FormatType::UNORM);
    case Format::R8_UINT:                   return CreateFormatIinfo(1, 8, FormatType::UINT);
    case Format::R8_SNORM:                  return CreateFormatIinfo(1, 8, FormatType::SNORM);
    case Format::R8_SINT:                   return CreateFormatIinfo(1, 8, FormatType::SINT);
    default:
        RS_ASSERT(false, "Unknown Format! Format: {} ({})", ToString(format), (uint32)format);
        return {};
        break;
    }
}

RS::Format RS::GetFormat(uint32 channelCount, uint32 bitDepth, FormatType type)
{
    RS_ASSERT(channelCount <= 4);
    RS_ASSERT(bitDepth == 8 || bitDepth == 16 || bitDepth == 32);

    switch (type)
    {
    case FormatType::TYPELESS:
    {
        if (bitDepth == 32)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA32_TYPELESS;
            case 3: return Format::RGB32_TYPELESS;
            case 2: return Format::RG32_TYPELESS;
            case 1: return Format::R32_TYPELESS;
            default:
                RS_ASSERT(false, "TYPELESS 32 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_TYPELESS;
            case 2: return Format::RG16_TYPELESS;
            case 1: return Format::R16_TYPELESS;
            default:
                RS_ASSERT(false, "TYPELESS 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_TYPELESS;
            case 2: return Format::RG8_TYPELESS;
            case 1: return Format::R8_TYPELESS;
            default:
                RS_ASSERT(false, "TYPELESS 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for TYPELESS formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::UNORM:
    {
        if (bitDepth == 32)
        {
            RS_ASSERT(false, "UNORM 32 bit does not support {} channels!", channelCount);
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_UNORM;
            case 2: return Format::RG16_UNORM;
            case 1: return Format::R16_UNORM;
            default:
                RS_ASSERT(false, "UNORM 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_UNORM;
            case 2: return Format::RG8_UNORM;
            case 1: return Format::R8_UNORM;
            default:
                RS_ASSERT(false, "UNORM 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for UNORM formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::UINT:
    {
        if (bitDepth == 32)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA32_UINT;
            case 3: return Format::RGB32_UINT;
            case 2: return Format::RG32_UINT;
            case 1: return Format::R32_UINT;
            default:
                RS_ASSERT(false, "UINT 32 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_UINT;
            case 2: return Format::RG16_UINT;
            case 1: return Format::R16_UINT;
            default:
                RS_ASSERT(false, "UINT 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_UINT;
            case 2: return Format::RG8_UINT;
            case 1: return Format::R8_UINT;
            default:
                RS_ASSERT(false, "UINT 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for UINT formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::SNORM:
    {
        if (bitDepth == 32)
        {
            RS_ASSERT(false, "SNORM 32 bit does not support {} channels!", channelCount);
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_SNORM;
            case 2: return Format::RG16_SNORM;
            case 1: return Format::R16_SNORM;
            default:
                RS_ASSERT(false, "SNORM 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_SNORM;
            case 2: return Format::RG8_SNORM;
            case 1: return Format::R8_SNORM;
            default:
                RS_ASSERT(false, "SNORM 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for SNORM formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::SINT:
    {
        if (bitDepth == 32)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA32_SINT;
            case 3: return Format::RGB32_SINT;
            case 2: return Format::RG32_SINT;
            case 1: return Format::R32_SINT;
            default:
                RS_ASSERT(false, "SINT 32 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_SINT;
            case 2: return Format::RG16_SINT;
            case 1: return Format::R16_SINT;
            default:
                RS_ASSERT(false, "SINT 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_SINT;
            case 2: return Format::RG8_SINT;
            case 1: return Format::R8_SINT;
            default:
                RS_ASSERT(false, "SINT 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for SINT formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::FLOAT:
    {
        if (bitDepth == 32)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA32_FLOAT;
            case 3: return Format::RGB32_FLOAT;
            case 2: return Format::RG32_FLOAT;
            case 1: return Format::R32_FLOAT;
            default:
                RS_ASSERT(false, "FLOAT 32 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 16)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA16_FLOAT;
            case 2: return Format::RG16_FLOAT;
            case 1: return Format::R16_FLOAT;
            default:
                RS_ASSERT(false, "FLOAT 16 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else if (bitDepth == 8)
        {
            RS_ASSERT(false, "FLOAT 8 bit does not support {} channels!", channelCount);
        }
        else
            RS_ASSERT(false, "Channel size is not supported for FLOAT formats! bitDepth:", bitDepth);
        break;
    }
    case FormatType::UNORM_SRGB:
    {
        if (bitDepth == 32)
        {
            RS_ASSERT(false, "UNORM_SRGB 32 bit does not support {} channels!", channelCount);
        }
        else if (bitDepth == 16)
        {
            RS_ASSERT(false, "UNORM_SRGB 16 bit does not support {} channels!", channelCount);
        }
        else if (bitDepth == 8)
        {
            switch (channelCount)
            {
            case 4: return Format::RGBA8_UNORM_SRGB;
            default:
                RS_ASSERT(false, "UNORM_SRGB 8 bit does not support {} channels!", channelCount);
                break;
            }
        }
        else
            RS_ASSERT(false, "Channel size is not supported for UNORM_SRGB formats! bitDepth:", bitDepth);
        break;
    }
    default:
        RS_ASSERT(false, "Type cannot be converted to DXGI_Format! Type:", (uint32)type);
        break;
    }
    return Format::UNKNOWN;
}

RS::Format RS::GetFormat(const FormatInfo& info)
{
    return GetFormat(info.channelCount, info.bitDepth, info.formatType);
}

const char* RS::ToString(Format format)
{
    switch (format)
    {
#define RS_FORMAT_NAME(name) case Format::name: return #name;
    RS_FORMAT_NAME(UNKNOWN)
    RS_FORMAT_NAME(RGBA32_TYPELESS) RS_FORMAT_NAME(RGBA32_FLOAT) RS_FORMAT_NAME(RGBA32_UINT) RS_FORMAT_NAME(RGBA32_SINT)
    RS_FORMAT_NAME(RGBA16_TYPELESS) RS_FORMAT_NAME(RGBA16_FLOAT) RS_FORMAT_NAME(RGBA16_UNORM) RS_FORMAT_NAME(RGBA16_UINT)
    RS_FORMAT_NAME(RGBA16_SNORM) RS_FORMAT_NAME(RGBA16_SINT) RS_FORMAT_NAME(RGB10A2_TYPELESS) RS_FORMAT_NAME(RGB10A2_UNORM)
    RS_FORMAT_NAME(RGB10A2_UINT) RS_FORMAT_NAME(RGBA8_TYPELESS) RS_FORMAT_NAME(RGBA8_UNORM) RS_FORMAT_NAME(RGBA8_UNORM_SRGB)
    RS_FORMAT_NAME(RGBA8_UINT) RS_FORMAT_NAME(RGBA8_SNORM) RS_FORMAT_NAME(RGBA8_SINT) RS_FORMAT_NAME(BGRA8_UNORM)
    RS_FORMAT_NAME(BGRA8_UNORM_SRGB) RS_FORMAT_NAME(RGB32_TYPELESS) RS_FORMAT_NAME(RGB32_FLOAT) RS_FORMAT_NAME(RGB32_UINT)
    RS_FORMAT_NAME(RGB32_SINT) RS_FORMAT_NAME(RG11B10_FLOAT) RS_FORMAT_NAME(RG32_TYPELESS) RS_FORMAT_NAME(RG32_FLOAT)
    RS_FORMAT_NAME(RG32_UINT) RS_FORMAT_NAME(RG32_SINT) RS_FORMAT_NAME(RG16_TYPELESS) RS_FORMAT_NAME(RG16_FLOAT)
    RS_FORMAT_NAME(RG16_UNORM) RS_FORMAT_NAME(RG16_UINT) RS_FORMAT_NAME(RG16_SNORM) RS_FORMAT_NAME(RG16_SINT)
    RS_FORMAT_NAME(D24_UNORM_S8_UINT) RS_FORMAT_NAME(D32_FLOAT_S8X24_UINT) RS_FORMAT_NAME(RG8_TYPELESS) RS_FORMAT_NAME(RG8_UNORM)
    RS_FORMAT_NAME(RG8_UINT) RS_FORMAT_NAME(RG8_SNORM) RS_FORMAT_NAME(RG8_SINT) RS_FORMAT_NAME(R32_TYPELESS)
    RS_FORMAT_NAME(D32_FLOAT) RS_FORMAT_NAME(R32_FLOAT) RS_FORMAT_NAME(R32_UINT) RS_FORMAT_NAME(R32_SINT)
    RS_FORMAT_NAME(R16_TYPELESS) RS_FORMAT_NAME(R16_FLOAT) RS_FORMAT_NAME(D16_UNORM) RS_FORMAT_NAME(R16_UNORM)
    RS_FORMAT_NAME(R16_UINT) RS_FORMAT_NAME(R16_SNORM) RS_FORMAT_NAME(R16_SINT) RS_FORMAT_NAME(R8_TYPELESS)
    RS_FORMAT_NAME(R8_UNORM) RS_FORMAT_NAME(R8_UINT) RS_FORMAT_NAME(R8_SNORM) RS_FORMAT_NAME(R8_SINT)
    RS_FORMAT_NAME(BC1_UNORM) RS_FORMAT_NAME(BC1_UNORM_SRGB) RS_FORMAT_NAME(BC2_UNORM) RS_FORMAT_NAME(BC2_UNORM_SRGB)
    RS_FORMAT_NAME(BC3_UNORM) RS_FORMAT_NAME(BC3_UNORM_SRGB) RS_FORMAT_NAME(BC4_UNORM) RS_FORMAT_NAME(BC4_SNORM)
    RS_FORMAT_NAME(BC5_UNORM) RS_FORMAT_NAME(BC5_SNORM) RS_FORMAT_NAME(BC6H_UF16) RS_FORMAT_NAME(BC6H_SF16)
    RS_FORMAT_NAME(BC7_UNORM) RS_FORMAT_NAME(BC7_UNORM_SRGB)
#undef RS_FORMAT_NAME
    default: return "INVALID_FORMAT";
    }
}

uint32 RS::GetFormatBitsPerPixel(Format format)
{
    switch (format)
    {
    case Format::UNKNOWN: return 0;
    case Format::BC1_UNORM: case Format::BC1_UNORM_SRGB:
    case Format::BC4_UNORM: case Format::BC4_SNORM:
        return 4;
    case Format::BC2_UNORM: case Format::BC2_UNORM_SRGB:
    case Format::BC3_UNORM: case Format::BC3_UNORM_SRGB:
    case Format::BC5_UNORM: case Format::BC5_SNORM:
    case Format::BC6H_UF16: case Format::BC6H_SF16:
    case Format::BC7_UNORM: case Format::BC7_UNORM_SRGB:
        return 8;
    case Format::RGB10A2_TYPELESS: case Format::RGB10A2_UNORM: case Format::RGB10A2_UINT:
    case Format::RG11B10_FLOAT:
    case Format::D24_UNORM_S8_UINT:
        return 32;
    case Format::D32_FLOAT_S8X24_UINT:
        return 64;
    default:
    {
        const FormatInfo info = GetFormatInfo(format);
        return info.channelCount * info.bitDepth;
    }
    }
}

bool RS::IsDepthFormat(Format format)
{
    return format == Format::D32_FLOAT || format == Format::D16_UNORM
        || format == Format::D24_UNORM_S8_UINT || format == Format::D32_FLOAT_S8X24_UINT;
}

bool RS::HasStencil(Format format)
{
    return format == Format::D24_UNORM_S8_UINT || format == Format::D32_FLOAT_S8X24_UINT;
}

bool RS::IsCompressedFormat(Format format)
{
    return format >= Format::BC1_UNORM && format <= Format::BC7_UNORM_SRGB;
}

bool RS::IsSRGBFormat(Format format)
{
    switch (format)
    {
    case Format::RGBA8_UNORM_SRGB: case Format::BGRA8_UNORM_SRGB:
    case Format::BC1_UNORM_SRGB: case Format::BC2_UNORM_SRGB:
    case Format::BC3_UNORM_SRGB: case Format::BC7_UNORM_SRGB:
        return true;
    default:
        return false;
    }
}

uint64 RS::GetFormatRowPitch(Format format, uint32 width)
{
    if (IsCompressedFormat(format))
    {
        const uint64 blockCount = std::max<uint64>(1u, ((uint64)width + 3u) / 4u);
        const uint64 bytesPerBlock = GetFormatBitsPerPixel(format) * 16u / 8u;
        return blockCount * bytesPerBlock;
    }
    return ((uint64)width * GetFormatBitsPerPixel(format) + 7u) / 8u;
}
