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
*/
void aesd_circular_buffer_add_entry(struct aesd_circular_buffer *buffer, const struct aesd_buffer_entry *add_entry)
{
   if(buffer == NULL || add_entry == NULL)
   {
        return;
   }

   // Write into the input offset, even if the buffer is full, we overwrite
   // the oldest entry
   buffer->entry[buffer->in_offs] = *add_entry;
   INCREMENT_OFFS_WITH_ROLLOVER(buffer->in_offs);

   // If it was already full, then increment out offset so that the 
   // next read gets the "new" oldest entry
   if(buffer->full == true)
   {
       INCREMENT_OFFS_WITH_ROLLOVER(buffer->out_offs);
   }

   // If the two offsets are equal after adding an entry, then the buffer is full
   if(buffer->in_offs == buffer->out_offs)
   {
        buffer->full = true;
   }
}

/**
* Initializes the circular buffer described by @param buffer to an empty struct
*/
void aesd_circular_buffer_init(struct aesd_circular_buffer *buffer)
{
    memset(buffer,0,sizeof(struct aesd_circular_buffer));
}
