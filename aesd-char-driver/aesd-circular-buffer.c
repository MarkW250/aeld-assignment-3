/**
 * @file aesd-circular-buffer.c
 * @brief Functions and data related to a circular buffer imlementation
 *
 * @author Dan Walkes
 * @date 2020-03-01
 * @copyright Copyright (c) 2020
 *
 */

#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#include "aesd-circular-buffer.h"

#define INCREMENT_OFFS_WITH_ROLLOVER(x)                     \
    do                                                      \
    {                                                       \
        x++;                                                \
        if(x >= AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED)    \
        {                                                   \
            x = 0;                                          \
        }                                                   \
    }while(0);

static inline bool IsBufferEmpty(struct aesd_circular_buffer const *buffer)
{
    if((buffer->full == false) && (buffer->in_offs == buffer->out_offs))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**
 * @param buffer the buffer to search for corresponding offset.  Any necessary locking must be performed by caller.
 * @param char_offset the position to search for in the buffer list, describing the zero referenced
 *      character index if all buffer strings were concatenated end to end
 * @param entry_offset_byte_rtn is a pointer specifying a location to store the byte of the returned aesd_buffer_entry
 *      buffptr member corresponding to char_offset.  This value is only set when a matching char_offset is found
 *      in aesd_buffer.
 * @return the struct aesd_buffer_entry structure representing the position described by char_offset, or
 * NULL if this position is not available in the buffer (not enough data is written).
 */
struct aesd_buffer_entry *aesd_circular_buffer_find_entry_offset_for_fpos(struct aesd_circular_buffer *buffer,
            size_t char_offset, size_t *entry_offset_byte_rtn )
{
    if(buffer == NULL)
    {
        return NULL;
    }

    size_t current_offset = 0;
    size_t index = buffer->out_offs;    // Start at oldest entry

    // Check if buffer is empty
    if(IsBufferEmpty(buffer))
    {
        return NULL;
    }

    while(1)
    {
        struct aesd_buffer_entry* currentEntry = &buffer->entry[index];

        if(currentEntry->buffptr == NULL || currentEntry->size == 0)
        {
            // skip empty buffers
        }
        else
        {
            if(current_offset + currentEntry->size > char_offset)
            {
                // Character is within this entry
                if(entry_offset_byte_rtn != NULL)
                {
                    *entry_offset_byte_rtn = char_offset - current_offset;
                }
                return currentEntry;
            }
        }

        current_offset += currentEntry->size;
        INCREMENT_OFFS_WITH_ROLLOVER(index);
        if(index == buffer->in_offs)
        {
            // We just did our last entry. We can exit here
            break;
        }
    }
    return NULL;
}

/**
* Adds entry @param add_entry to @param buffer in the location specified in buffer->in_offs.
* If the buffer was already full, overwrites the oldest entry and advances buffer->out_offs to the
* new start location.
* Any necessary locking must be handled by the caller
* Any memory referenced in @param add_entry must be allocated by and/or must have a lifetime managed by the caller.
* @return If an entry was replaced, the function will return a pointer to the replaced entry's buffer so that the 
*         user can deallocate it if necessary. Otherwise, NULL is returned.
*/
const char* aesd_circular_buffer_add_entry(struct aesd_circular_buffer *buffer, const struct aesd_buffer_entry *add_entry)
{
    const char* replacedEntryBuffer = NULL;

   if(buffer == NULL || add_entry == NULL)
   {
        return replacedEntryBuffer;
   }

   // Write into the input offset. If the buffer is full, first get the buffer of
   // the oldest entry to return to the caller, and increment the output offset
   // to point to the "new" oldest entry
   if(buffer->full == true)
   {
        replacedEntryBuffer = buffer->entry[buffer->out_offs].buffptr;
        INCREMENT_OFFS_WITH_ROLLOVER(buffer->out_offs);
   }
   buffer->entry[buffer->in_offs] = *add_entry;
   INCREMENT_OFFS_WITH_ROLLOVER(buffer->in_offs);

   // If the two offsets are equal after adding an entry, then the buffer is full
   if(buffer->in_offs == buffer->out_offs)
   {
        buffer->full = true;
   }

   return replacedEntryBuffer;
}

const char* aesd_circular_buffer_pop(struct aesd_circular_buffer *buffer, char* outBuffer, size_t* size)
{
    if(buffer == NULL || size == NULL)
    {
        return NULL;
    }

    if(IsBufferEmpty(buffer))
    {
        *size = 0;
        return NULL;
    }

    struct aesd_buffer_entry* currentEntry = &buffer->entry[buffer->out_offs];
    if(currentEntry->buffptr == NULL || currentEntry->size == 0)
    {
        // Should not have gotten here
        *size = 0;
        return NULL;
    }

    size_t bytesToCopy = currentEntry->size > *size ? *size : currentEntry->size;
    memcpy(outBuffer, currentEntry->buffptr, bytesToCopy);
    *size = bytesToCopy;

    // Clear the slot so stale pointers are never freed again (e.g. on module cleanup)
    const char* poppedBuffer = currentEntry->buffptr;
    currentEntry->buffptr = NULL;
    currentEntry->size = 0;

    INCREMENT_OFFS_WITH_ROLLOVER(buffer->out_offs);
    buffer->full = false;

    return poppedBuffer;
}

int aesd_circular_buffer_size(struct aesd_circular_buffer *buffer)
{
    int size = 0;
    struct aesd_buffer_entry* entry;
    uint8_t index;

    AESD_CIRCULAR_BUFFER_FOREACH(entry,buffer,index) {
        if(entry->buffptr != NULL)
        {
            size += entry->size;
        }
    }

    return size;
}

int aesd_circular_buffer_find_fpos_for_entry(struct aesd_circular_buffer *buffer, uint32_t entryIndex, uint32_t offsetInEntry)
{
    // Starting from current output entry (which will have index 0), go to the entry
    // with index entryIndex (while keeping track of all the bytes "skipped over"
    // in the other entries), and then add the offsetInEntry, making sure we all
    // always in bounds of the buffer and the selected entry. Return -1 if it was
    // out of bounds

    if(buffer == NULL)
    {
        return -1;
    }

    if(IsBufferEmpty(buffer))
    {
        return -1;
    }

    if(entryIndex >= AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED)
    {
        return -1;
    }

    uint32_t currentIndex = 0;
    uint32_t offsetInArray = buffer->out_offs;
    struct aesd_buffer_entry* currentEntry = &buffer->entry[offsetInArray];
    int filePos = 0;
    while(currentIndex != entryIndex)
    {
        if((currentEntry->buffptr == NULL) || (currentEntry->size == 0))
        {
            // Should never get here, but just in case...
            return -1;
        }

        filePos += currentEntry->size;
        currentIndex++;
        INCREMENT_OFFS_WITH_ROLLOVER(offsetInArray);
        currentEntry = &buffer->entry[offsetInArray];
    }

    if((currentEntry->buffptr == NULL) || (currentEntry->size == 0))
    {
        // Again, should never get here, but just in case...
        return -1;
    }

    if(offsetInEntry >= currentEntry->size)
    {
        return -1;
    }

    filePos += offsetInEntry;

    return filePos;
}

/**
* Initializes the circular buffer described by @param buffer to an empty struct
*/
void aesd_circular_buffer_init(struct aesd_circular_buffer *buffer)
{
    memset(buffer,0,sizeof(struct aesd_circular_buffer));
}
