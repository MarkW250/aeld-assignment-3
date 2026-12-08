/**
 * @file aesdchar.c
 * @brief Functions and data related to the AESD char driver implementation
 *
 * Based on the implementation of the "scull" device driver, found in
 * Linux Device Drivers example code.
 *
 * @author Dan Walkes
 * @date 2019-10-22
 * @copyright Copyright (c) 2019
 *
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/cdev.h>
#include <linux/fs.h> // file_operations
#include "aesdchar.h"
#include "aesd_ioctl.h"
#include "aesd-circular-buffer.h"
int aesd_major =   0; // use dynamic major
int aesd_minor =   0;

MODULE_AUTHOR("Your Name Here"); /** TODO: fill in your name **/
MODULE_LICENSE("Dual BSD/GPL");

struct aesd_dev aesd_device;

static int aesd_open(struct inode *inode, struct file *filp)
{
    PDEBUG("open\n");
    struct aesd_dev *myDevice = container_of(inode->i_cdev, struct aesd_dev, cdev);
    filp->private_data = myDevice;

    return 0;
}

static int aesd_release(struct inode *inode, struct file *filp)
{
    PDEBUG("release\n");
    return 0;
}

static ssize_t aesd_read(struct file *filp, char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval = 0;
    struct aesd_dev* dev = filp->private_data;
    PDEBUG("read %zu bytes with offset %lld\n",count,*f_pos);

    int result = mutex_lock_interruptible(&dev->mut);
    if(result)
    {
        retval = -EINTR;
    }
    else
    {
        size_t offsetIntoEntry = 0;
        struct aesd_buffer_entry* entry = aesd_circular_buffer_find_entry_offset_for_fpos(&dev->buffer, *f_pos, &offsetIntoEntry);
        if(entry == NULL)
        {
            retval = 0;
        }
        else
        {
            int bytesToCopy = entry->size - offsetIntoEntry;
            if(bytesToCopy > count)
            {
                bytesToCopy = count;
            }
            PDEBUG("copying %zu bytes to user buffer\n",bytesToCopy);
            int bytesNotCopied = copy_to_user(buf, &entry->buffptr[offsetIntoEntry], bytesToCopy);
            retval = bytesToCopy - bytesNotCopied;
        }
        mutex_unlock(&dev->mut);
    }


    if(retval > 0)
    {
        *f_pos += retval;
    }

    return retval;
}

static ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval = -ENOMEM;
    bool mutex_locked = false;
    PDEBUG("write %zu bytes with offset %lld\n",count,*f_pos);

    struct aesd_dev* dev = filp->private_data;

    int offset = 0;
    int result = mutex_lock_interruptible(&dev->mut);
    if(result)
    {
        retval = -EINTR;
        goto exit_failed;
    }
    mutex_locked = true;


    while(offset < count)
    {
        // Look for newline
        int newLineOffset = -1;
        for(int i = offset; i < count; i++)
        {
            if(buf[i] == '\n')
            {
                newLineOffset = i;
                break;
            }
        }

        // Adding an entry is split into 3 cases, followed by a common code section:
        // 1. There is a new line detected since the last entry, and we do not have
        //    intermediate bytes in our working buffer
        // 2. There is a new line detected but we have bytes in our working buffer
        // 3. There is residual data that needs to be added to our working buffer
        // The common section will:
        //  - Copy data from the user buffer into the new entry
        //  - Populate the new entry structure
        //  - Add the new entry to the appropriate circular buffer
        // The cases above must set all of the following variables for the common section
        // to work, including allocating data for the char buffer of the new entry
        size_t entrySize = 0;                               // Size of the entry we are adding to the circular buffer
        char* bufferToCopyTo = NULL;                        // Where to copy user data to
        size_t bytesToCopyFromUser = 0;                     // Number of bytes to copy from user data
        struct aesd_circular_buffer* bufferToAdd = NULL;    // Which circular buffer to add the new entry
        char* newData = NULL;                               // Buffer of the new entry
        if((dev->intermediateBytesAvailable == 0) && (newLineOffset >= 0))
        {
            // Here we have received an entire entry and no intermediate bytes so we can 
            // add it directly to the main buffer
            bufferToAdd = &dev->buffer;
            entrySize = newLineOffset - offset + 1;
            bytesToCopyFromUser = entrySize;

            newData = kmalloc(entrySize, GFP_KERNEL);
            if(newData == NULL)
            {
                retval = -ENOMEM;
                goto exit_failed;
            }
            bufferToCopyTo = newData;
        }
        else if((dev->intermediateBytesAvailable > 0) && (newLineOffset >= 0))
        {
            // Here we have reached the end of an entry, but first need to copy
            // bytes from our intermediate buffer into the new entry
            bytesToCopyFromUser = newLineOffset - offset + 1;
            entrySize = dev->intermediateBytesAvailable + bytesToCopyFromUser;
            bufferToAdd = &dev->buffer;

            newData = kmalloc(entrySize, GFP_KERNEL);
            if(newData == NULL)
            {
                retval = -ENOMEM;
                goto exit_failed;
            }

            // Copy from working buffer to entry data
            size_t entryOffset = 0;
            while(dev->intermediateBytesAvailable > 0)
            {
                size_t size = dev->intermediateBytesAvailable;
                const char* oldData = aesd_circular_buffer_pop(&dev->workingBuffer, &newData[entryOffset], &size);
                dev->intermediateBytesAvailable -= size;
                kfree(oldData);
                entryOffset += size;
            }

            bufferToCopyTo = &newData[entryOffset];
        }
        else
        {
            // Here we have reached the end of the buffer with no new line, so 
            // we need to add this residual data to our intermediate buffer
            entrySize = count - offset;
            bufferToAdd = &dev->workingBuffer;
            bytesToCopyFromUser = entrySize;

            newData = kmalloc(entrySize, GFP_KERNEL);
            if(newData == NULL)
            {
                retval = -ENOMEM;
                goto exit_failed;
            }
            bufferToCopyTo = newData;
            dev->intermediateBytesAvailable += entrySize;

        }

        // Copy data from the user
        size_t notCopied = copy_from_user(bufferToCopyTo, &buf[offset], bytesToCopyFromUser);
        if(notCopied)
        {
            kfree(newData);
            retval = -EFAULT;
            goto exit_failed;
        }
        struct aesd_buffer_entry newEntry;
        newEntry.buffptr = newData;
        newEntry.size = entrySize;
        offset += bytesToCopyFromUser;


        // Add the new entry to the necessary buffer
        const char* replacedBuffer = aesd_circular_buffer_add_entry(bufferToAdd, &newEntry);
        if(replacedBuffer != NULL)
        {
            kfree(replacedBuffer);
        }
    }

    mutex_unlock(&dev->mut);

    return offset;

    exit_failed:
    if(mutex_locked)
    {
        mutex_unlock(&dev->mut);
    }
    return retval;
}

static loff_t aesd_lseek(struct file *file, loff_t offset, int whence)
{
    struct aesd_dev* dev = file->private_data;
    bool mutex_locked = false;
    loff_t newOffset = 0; 
    
    int result = mutex_lock_interruptible(&dev->mut);
    if(result)
    {
        newOffset = -EINTR;
        goto exit_cleanup;
    }
    mutex_locked = true;

    int bufferSize = aesd_circular_buffer_size(&dev->buffer);

    switch(whence)
    {

        case SEEK_SET:
        {
            newOffset = offset;
            break;
        }

        case SEEK_CUR:
        {
            newOffset = file->f_pos + offset;
            break;
        }

        case SEEK_END:
        {
            newOffset = bufferSize + offset;
            break;
        }

        default:
        {
            newOffset = -EINVAL;
            goto exit_cleanup;
            break;
        }
    }

    if(newOffset < 0 || newOffset > bufferSize)
    {
        newOffset = -EINVAL;
        goto exit_cleanup;
    }

    file->f_pos = newOffset;

    exit_cleanup:
    if(mutex_locked)
    {
        mutex_unlock(&dev->mut);
    }

    return newOffset;
}

static long aesd_ioctl(struct file *file, unsigned int ioctl_command, unsigned long arg)
{
    long retVal = -EINVAL;
    struct aesd_seekto* commandDataUser = (struct aesd_seekto*)arg;
    struct aesd_seekto commandData;
    struct aesd_dev* dev = file->private_data;
    bool mutex_locked = false;

    PDEBUG("ioctl command 0x%08X\n",ioctl_command);

    int result = mutex_lock_interruptible(&dev->mut);
    if(result)
    {
        retVal = -EINTR;
        goto exit_cleanup;
    }
    mutex_locked = true;

    switch (ioctl_command)
    {
        case AESDCHAR_IOCSEEKTO:
        {
            int notCopied = copy_from_user(&commandData, commandDataUser, sizeof(struct aesd_seekto));
            if(notCopied > 0)
            {
                retVal = -EFAULT;
                goto exit_cleanup;
            }
            uint32_t cmdIndex = commandData.write_cmd;
            uint32_t cmdOffset = commandData.write_cmd_offset;
            PDEBUG("received AESDCHAR_IOCSEEKTO with write_cmd: %d, write_cmd_offset: %d \n",cmdIndex, cmdOffset);
            int position = aesd_circular_buffer_find_fpos_for_entry(&dev->buffer, cmdIndex, cmdOffset);
            PDEBUG("Calculated position in file: %d\n", position);
            if(position < 0)
            {
                retVal = -EINTR;
                goto exit_cleanup;
            }
            file->f_pos = position;
            retVal = 0;
            break;
        }

        default:
        {
            retVal = -ENOTSUPP;
            goto exit_cleanup;
            break;
        }
    }

    exit_cleanup:
    if(mutex_locked)
    {
        mutex_unlock(&dev->mut);
    }

    return retVal;
}

struct file_operations aesd_fops = {
    .owner =    THIS_MODULE,
    .read =     aesd_read,
    .write =    aesd_write,
    .open =     aesd_open,
    .release =  aesd_release,
    .llseek =  aesd_lseek,
    .unlocked_ioctl = aesd_ioctl,
};

static int aesd_setup_cdev(struct aesd_dev *dev)
{
    int err, devno = MKDEV(aesd_major, aesd_minor);

    cdev_init(&dev->cdev, &aesd_fops);
    dev->cdev.owner = THIS_MODULE;
    dev->cdev.ops = &aesd_fops;
    err = cdev_add (&dev->cdev, devno, 1);
    if (err) {
        printk(KERN_ERR "Error %d adding aesd cdev", err);
    }
    return err;
}



static int aesd_init_module(void)
{
    dev_t dev = 0;
    int result;
    result = alloc_chrdev_region(&dev, aesd_minor, 1,
            "aesdchar");
    aesd_major = MAJOR(dev);
    if (result < 0) {
        printk(KERN_WARNING "Can't get major %d\n", aesd_major);
        return result;
    }
    memset(&aesd_device,0,sizeof(struct aesd_dev));

    /**
     * TODO: initialize the AESD specific portion of the device
     */
    mutex_init(&aesd_device.mut);

    result = aesd_setup_cdev(&aesd_device);

    if( result ) {
        mutex_destroy(&aesd_device.mut);
        unregister_chrdev_region(dev, 1);
    }
    return result;

}

static void aesd_cleanup_module(void)
{
    dev_t devno = MKDEV(aesd_major, aesd_minor);

    cdev_del(&aesd_device.cdev);

    // Free all data that we might have
    struct aesd_buffer_entry* entry;
    uint8_t index;
    AESD_CIRCULAR_BUFFER_FOREACH(entry,&aesd_device.buffer,index) {
        kfree(entry->buffptr);
        entry->buffptr = NULL;
        entry->size = 0;
    }
    AESD_CIRCULAR_BUFFER_FOREACH(entry,&aesd_device.workingBuffer,index) {
        kfree(entry->buffptr);
        entry->buffptr = NULL;
        entry->size = 0;
    }

    mutex_destroy(&aesd_device.mut);
    unregister_chrdev_region(devno, 1);
}

module_init(aesd_init_module);
module_exit(aesd_cleanup_module);
