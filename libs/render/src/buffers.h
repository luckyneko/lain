#pragma once

// Putting records on a device, and keeping the first thing it refuses. Private to lain::render.

#include <archimedes/acmBuffer.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmTypes.h>

#include <cstddef>
#include <initializer_list>
#include <vector>

namespace lain::render::detail
{
	// Makes `error` the first refusal among `later`, unless it already holds one.
	inline void keepFirst(acm::Error& error, std::initializer_list<acm::Error> later)
	{
		for (const acm::Error& next : later)
		{
			if (!error)
				error = next;
		}
	}

	// Makes `buffer` a new one of `usage` holding `records`, or returns the device's refusal. An empty list
	// makes one of a single zeroed record, since a buffer cannot be empty.
	template <typename Record>
	acm::Error makeBuffer(acm::Device& device, acm::BufferUsage usage, const std::vector<Record>& records, acm::Buffer& buffer)
	{
		const std::vector<Record> none(1, Record{});
		const std::vector<Record>& held = records.empty() ? none : records;
		const std::size_t bytes = held.size() * sizeof(Record);
		buffer = device.createBuffer(bytes, usage);
		return buffer.valid() ? buffer.write(held.data(), bytes) : buffer.error();
	}
} // namespace lain::render::detail
