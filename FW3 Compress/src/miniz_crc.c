#include <miniz.h>
#include <libdeflate.h>

mz_ulong mz_crc32(mz_ulong crc, const mz_uint8 *data, size_t size)
{
    return libdeflate_crc32((uint32_t)crc, data, size);
}
