#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/sched.h>
/*重要实现：实现自定义字符设备，并加入mutex处理共享资源
算法：对buf使用单次读取单次写入，结束后清除缓冲区
后续变种算法：模型2、可以多次写入一段信息，并可多段读取
    模型3、实现ring环形缓冲区，可以读取数据流信息
*/
/*-V3*/
static wait_queue_head_t read_queue;
static size_t has_data;

#define DEVICE_NAME "mychar"
#define CLASS_NAME "mychar_class"
/*-V2*/
#define BUFFER_SIZE 256
/*-V2*/
static char device_buffer[BUFFER_SIZE];
static DEFINE_MUTEX(mychar_mutex);
static size_t mychar_data_len ;

static dev_t dev_num;
static struct cdev my_cdev;
static struct class *mychar_class = NULL;
static struct device *mychar_device = NULL;


static int my_open(struct inode *inode,struct file *file)
{
    printk(KERN_INFO "mychar:open\n");
    return 0;
}

/*
 代码流程:
1. 首先检查用户请求读取的字节数是否为0，如果是0，直接返回0表示没有数据可读。
2. 获取互斥锁，确保在读取数据时不会被其他进程干扰。
3. 检查当前指针位置是否已经超过了数据长度，如果是，说明没有数据可读了，释放互斥锁并返回0表示读完了。
4. 计算可用字节数，即数据长度减去当前指针位置。
5. 计算实际要读取的字节数，即用户请求的字节数和可用字节数中的较小值。
6. 使用copy_to_user函数将数据从内核空间复制到用户空间，如果复制成功，更新当前指针位置，释放互�
斥锁，打印日志并返回实际读取的字节数；如果复制失败，释放互斥锁，打印错误日志并返回-EFAULT表示发生错误。

注意点：ppos是否超过buffer长度，复制到用户buf，移动ppos指针

*/
static ssize_t my_read(struct file *file,char __user *buf,size_t count,loff_t *ppos)
{
    size_t read_len;//可读字节数
    size_t available;//可用字节数
    int ret;

    if(count==0)
        return 0;

    mutex_lock(&mychar_mutex);

    if(*ppos >= mychar_data_len)//如果当前指针位置已经超过了数据长度，说明没有数据可读了，直接返回0表示读完了
    {
        mutex_unlock(&mychar_mutex);
        return 0;
    }
    //*ppos是当前指针指向位置，刚开始调用read时，*ppos为0，表示从缓冲区开头开始读。每次读完后，*ppos会增加已经读取的字节数，这样下一次调用read时，就会从上次结束的位置继续读取。
    available=mychar_data_len - *ppos;//可用字节数=数据长度-当前指针位置
    read_len=min(count,available);

    ret=copy_to_user(buf,device_buffer+*ppos,read_len);//返回值为0表示成功，非0表示失败，失败时返回值是未复制的字节数
    if(ret==0)
    {
        *ppos+=read_len;
        mutex_unlock(&mychar_mutex);
        printk(KERN_INFO "mychar:read %zu bytes\n",read_len);
        return read_len;
    }
    else
    {
        mutex_unlock(&mychar_mutex);
        printk(KERN_ERR "mychar:failed to copy data to user\n");
        return -EFAULT;
    }

    return 0;
}
/*
代码流程:
1. 首先检查用户请求写入的字节数是否为0，如果是0，直接返回0表示没有数据可写。
2. 计算实际要写入的字节数，即用户请求的字节数和缓冲区大小减1（留一个字节给字符串结束符）中的较小值。
3. 获取互斥锁，确保在写入数据时不会被其他进程干扰。
4. 清空设备缓冲区，为新的数据写入做好准备。
5. 使用copy_from_user函数将数据从用户空间复制到内核空间，如果复制成功，添加字符串结束符，更新数据长度，释放互斥锁，打印日志并返回实际写入的字节数；如果复制失败
，释放互斥锁，打印错误日志并返回-EFAULT表示发生错误。

注意点：写入数据时，先清空缓冲区，复制数据到内核空间，添加字符串结束符，更新数据长度
*/
static ssize_t my_write(struct file* file,const char __user* buf,size_t count,loff_t *ppos)
{
    size_t write_len;
    int ret;

    if(count==0)
        return 0;

    write_len=min(count,(size_t)(BUFFER_SIZE - 1));
    
    mutex_lock(&mychar_mutex);
    memset(device_buffer,0,BUFFER_SIZE);
    ret=copy_from_user(device_buffer,buf,write_len);

    if(ret != 0)
    {
        mutex_unlock(&mychar_mutex);
        printk(KERN_ERR "mychar:failed to copy data from user\n");
        return -EFAULT;

    }

    device_buffer[write_len]='\0';
    mychar_data_len=write_len;

    mutex_unlock(&mychar_mutex);
    printk(KERN_INFO "mychar:wrote %zu bytes\n",write_len);

    return write_len;
}

static int my_release(struct inode *inode,struct file *file)
{
    printk(KERN_INFO "mychar:release\n");
    return 0;
}

struct file_operations my_fos={
    .open=my_open,
    .read=my_read,
    .write=my_write,
    .release=my_release,
};

static int __init mychar_init(void)
{
    int ret;
    ret=alloc_chrdev_region(&dev_num,0,1,DEVICE_NAME);
    if(ret<0)
    {
        printk(KERN_ALERT "Failed to allocate a major number\n");
        return ret;
    }
    cdev_init(&my_cdev,&my_fos);
    my_cdev.owner=THIS_MODULE;

    ret=cdev_add(&my_cdev,dev_num,1);
    if(ret<0)
    {
        unregister_chrdev_region(dev_num,1);
        printk(KERN_ALERT "Failed to add cdev\n");
        return ret;
    }
    mychar_class=class_create(THIS_MODULE,CLASS_NAME);
    if(IS_ERR(mychar_class))
    {
        cdev_del(&my_cdev);
        unregister_chrdev_region(dev_num,1);
        printk(KERN_ALERT "Failed to create class\n");
        return PTR_ERR(mychar_class);
    }

    mychar_device=device_create(mychar_class,NULL,dev_num,NULL,DEVICE_NAME);
    if(IS_ERR(mychar_device))
    {
        class_destroy(mychar_class);
        cdev_del(&my_cdev);
        unregister_chrdev_region(dev_num,1);
        printk(KERN_ALERT "Failed to create device\n");
        return PTR_ERR(mychar_device);
    }
    printk(KERN_INFO "mychar:device created successfully\n");
    return 0;
}

static void __exit mychar_exit(void)
{
    device_destroy(mychar_class,dev_num);
    class_destroy(mychar_class);
    cdev_del(&my_cdev);
    unregister_chrdev_region(dev_num,1);
    printk(KERN_INFO "mychar:device removed successfully\n");
}


module_init(mychar_init);
module_exit(mychar_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Your Name");
MODULE_DESCRIPTION("A simple character device driver");
MODULE_VERSION("1.0");
