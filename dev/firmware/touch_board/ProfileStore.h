#pragma once
#include <esp_partition.h>
#include <esp_rom_crc.h>
#include "WireLink.h"

class ProfileStore {
  static constexpr uint32_t magic = 0x314D3250;
  static constexpr size_t sectorSize = 0x1000;
  struct Header { uint32_t tag, generation, size, crc; };
  static_assert(sizeof(Header) + pm::MaxSavedProfile <= sectorSize);
  const esp_partition_t *partition = nullptr;
  int active = -1;
  uint32_t generation = 0;

  static uint32_t checksum(const Header &header, const uint8_t *payload) {
    uint32_t crc = esp_rom_crc32_le(0, reinterpret_cast<const uint8_t *>(&header), offsetof(Header, crc));
    return esp_rom_crc32_le(crc, payload, header.size);
  }

  bool read(int slot, Header &header, uint8_t *payload) const {
    const size_t offset = slot * sectorSize;
    const void *mapped;
    esp_partition_mmap_handle_t handle;
    if (esp_partition_mmap(partition, offset, sectorSize, ESP_PARTITION_MMAP_DATA, &mapped, &handle) != ESP_OK)
      return false;
    memcpy(&header, mapped, sizeof(header));
    const bool sized = header.tag == magic && header.size && header.size <= pm::MaxSavedProfile;
    if (sized) memcpy(payload, static_cast<const uint8_t *>(mapped) + sizeof(header), header.size);
    esp_partition_munmap(handle);
    return sized && header.crc == checksum(header, payload);
  }

public:
  bool begin() {
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "profile");
    return partition && partition->size >= 2 * sectorSize && !partition->encrypted;
  }

  size_t load(uint8_t *payload) {
    uint8_t candidate[pm::MaxSavedProfile];
    size_t length = 0;
    for (int slot = 0; slot < 2; ++slot) {
      Header header;
      if (!read(slot, header, candidate)) continue;
      if (active >= 0 && int32_t(header.generation - generation) <= 0) continue;
      active = slot;
      generation = header.generation;
      length = header.size;
      memcpy(payload, candidate, length);
    }
    return length;
  }

  // A record becomes readable only after the payload and its header are durable.
  esp_err_t save(const uint8_t *payload, size_t length) {
    const int slot = active == 0 ? 1 : 0;
    const size_t offset = slot * sectorSize;
    Header header = {magic, generation + 1, uint32_t(length), 0};
    header.crc = checksum(header, payload);
    esp_err_t result = esp_partition_erase_range(partition, offset, sectorSize);
    if (result != ESP_OK) return result;
    result = esp_partition_write(partition, offset + sizeof(header), payload, length);
    if (result != ESP_OK) return result;
    result = esp_partition_write(partition, offset, &header, sizeof(header));
    if (result != ESP_OK) return result;
    Header verified;
    uint8_t contents[pm::MaxSavedProfile];
    if (!read(slot, verified, contents) || verified.generation != header.generation ||
        verified.size != length || memcmp(payload, contents, length)) return ESP_ERR_INVALID_CRC;
    active = slot;
    generation = header.generation;
    return ESP_OK;
  }
};
