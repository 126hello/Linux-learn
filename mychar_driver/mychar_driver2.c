#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>

#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/list.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/poll.h>
#include <linux/errno.h>

#define DEVICE_NAME "mychar"
#define CLASS_NAME  "mychar_class"

#define MYCHAR_MAX_MSG_SIZE 256
#define MYCHAR_MAX_MSGS     16

struct mychar_msg {
    struct list_head list;
    size_t len;
    char data[];
};

struct mychar_dev {
    dev_t devno;
    struct cdev cdev;
    struct class *class;
    struct device *device;

    struct mutex lock;
    wait_queue_head_t read_wq;
    wait_queue_head_t write_wq;

    struct list_head msg_list;
    atomic_t msg_count;
};

static struct mychar_dev g_mychar;
#define MYCHAR_BUF_SIZE 256

static int my_open(struct inode *inode,struct file *file)
{
    //container_of:根据inode获取mychar_dev，
    struct mychar_dev *dev = container_of(inode->i_cdev,struct mychar_dev,cdev);
    file->private_data = dev;
    return 0;
}
/*各个参数从何而来，要去哪里*/
static ssize_t my_read(struct file *file,char __user *buf,size_t count,loff_t *ppos)
{
    struct mychar_dev *dev = file->private_data;
    struct mychar_msg *msg;
    ssize_t ret;//可读字节数
    size_t len;//可用字节数
    
    if(count==0)
        return 0;
retry:
    if(0 == atomic_read(&dev->msg_count))
    {
        if(file->f_flags & O_NONBLOCK)
            return -EAGAIN;

       ret = wait_event_interruptible(
                    dev->read_wq,
                    atomic_read(&dev->msg_count) > 0
        );
       //user enter CTL-C to exit, ret will be -EINTR
       if(ret)return ret;
       /*拿到*/
    }  
    ret = mutex_lock_interruptible(&dev->lock);
    if(ret)return ret;
    /*我们在这里判断消息队列是否为空*/
    if(list_empty(&dev->msg_list))
    {
        mutex_unlock(&dev->lock);
        goto retry;
    }
    
    msg = list_first_entry(&dev->msg_list,struct mychar_msg,list);
    len = msg->len;
    
    if (count < len)
    {
        mutex_unlock(&dev->lock);
        return -EMSGSIZE;
    }

    if(copy_to_user(buf,msg->data,len)){
        mutex_unlock(&dev->lock);
        return -EFAULT;
    }

    list_del(&msg->list);
    atomic_dec(&dev->msg_count);
    mutex_unlock(&dev->lock);

    kfree(msg);

    wake_up_interruptible(&dev->write_wq);

    return len; 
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
    struct mychar_dev *dev=file->private_data;
    struct mychar_msg *msg;
    ssize_t ret;
/*1:对count的值进行判断*/
    if(count==0)
        return 0;

    if(count>MYCHAR_MAX_MSG_SIZE)
        return -EMSGSIZE;
/*2:*/
retry:
   if (atomic_read(&dev->msg_count) >= MYCHAR_MAX_MSGS)
   {
       if(file->f_flags & O_NONBLOCK)
           return -EAGAIN;

   ret=wait_event_interruptible(
       dev->write_wq,
       atomic_read(&dev->msg_count) < MYCHAR_MAX_MSGS
    );
    if(ret)return ret;
   }

   /*4:*/
   msg=kzalloc(sizeof(*msg) +count,GFP_KERNEL);
   if(!msg)return -ENOMEM;
   /*5:*/

   msg->len=count; 
   INIT_LIST_HEAD(&msg->list);

   if(copy_from_user(msg->data,buf,count)){
       kfree(msg);
       return -EFAULT;
   }

   ret=mutex_lock_interruptible(&dev->lock);
   if(ret) 
   {
    kfree(msg);
    return ret;
   }

   /*在开始写之前，一定要检测是否队列是满的，*/
   if(atomic_read(&dev->msg_count) >= MYCHAR_MAX_MSGS)
   {
       mutex_unlock(&dev->lock);
       kfree(msg);
       goto retry;
   }

   list_add_tail(&msg->list,&dev->msg_list);
   atomic_inc(&dev->msg_count);
   mutex_unlock(&dev->lock);

   wake_up_interruptible(&dev->read_wq);

   return count;
}

static int my_release(struct inode *inode,struct file *file)
{
    printk(KERN_INFO "mychar:release\n");
    return 0;
}
static __poll_t my_poll(struct file *file,poll_table *wait)
{
    struct mychar_dev *dev=file->private_data;//file是我的dev/muychar文件,->private_data就是我们的dev

    __poll_t mask=0;//创建一个__poll_t类型的变量mask,其实就是一个整型变量
    poll_wait(file,&dev->read_wq,wait);
    poll_wait(file,&dev->write_wq,wait);//将read_wq和write_wq加入到poll_wait队列中

    //判断消息队列中是否有数据,有数据就标注为
    if(atomic_read(&dev->msg_count)>0)
    {
        mask |= POLLIN | POLLRDNORM;
    }

    if(atomic_read(&dev->msg_count)<MYCHAR_MAX_MSGS)
    {
        mask |= POLLOUT | POLLWRNORM;
    }

    return mask;
}

struct file_operations my_fos={
    .owner=THIS_MODULE,
    .open=my_open,
    .read=my_read,
    .write=my_write,
    .release=my_release,
    .poll=my_poll
};

static int __init mychar_init(void)
{
    int ret;
    struct mychar_dev *dev=&g_mychar;

    /*dev设置*/
    memset(dev,0,sizeof(struct mychar_dev));
    
    mutex_init(&dev->lock);
    init_waitqueue_head(&dev->read_wq);
    init_waitqueue_head(&dev->write_wq);
    INIT_LIST_HEAD(&dev->msg_list);
    atomic_set(&dev->msg_count,0);

    ret=alloc_chrdev_region(&dev->devno,0,1,DEVICE_NAME);

    if(ret<0)
    {
        printk(KERN_ALERT "Failed to allocate a major number\n");
        return ret;
    }
    cdev_init(&dev->cdev,&my_fos);
    

    ret=cdev_add(&dev->cdev,dev->devno,1);
    if(ret<0)
    {
        printk(KERN_ALERT "Failed to add cdev\n");
        goto err_unregister;
    }
    dev->class=class_create(THIS_MODULE,CLASS_NAME);
    if(IS_ERR(dev->class))
    {
        printk(KERN_ALERT "Failed to create class\n");
        ret=PTR_ERR(dev->class);
        goto err_cdev_del;
    }

    dev->device=device_create(dev->class,NULL,dev->devno,NULL,DEVICE_NAME);
    if(IS_ERR(dev->device))
    {
        printk(KERN_ALERT "Failed to create device\n");
        ret=PTR_ERR(dev->device);
        goto err_class_destroy;
    }

    printk(KERN_INFO "mychar:device created successfully\n");
    return 0;

err_class_destroy:
    class_destroy(dev->class);

err_cdev_del:
    cdev_del(&dev->cdev);

err_unregister:
    unregister_chrdev_region(dev->devno,1);

    return ret;
}

static void mychar_purge_messages(struct mychar_dev *dev)
{
    struct mychar_msg *msg;
    struct mychar_msg *tmp;

    mutex_lock(&dev->lock);

    list_for_each_entry_safe(msg, tmp, &dev->msg_list, list) {
        list_del(&msg->list);
        kfree(msg);
    }

    atomic_set(&dev->msg_count, 0);

    mutex_unlock(&dev->lock);
}

static void __exit mychar_exit(void)
{
    struct mychar_dev *dev = &g_mychar;

    device_destroy(dev->class, dev->devno);
    class_destroy(dev->class);
    cdev_del(&dev->cdev);
    unregister_chrdev_region(dev->devno, 1);

    mychar_purge_messages(dev);
}

module_init(mychar_init);
module_exit(mychar_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("bing bing");
MODULE_DESCRIPTION("Message queue based character device driver");
