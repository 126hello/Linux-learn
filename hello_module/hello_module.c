#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

static int __init hello_init(void) {
    printk(KERN_INFO "Hello, World! This is a kernel module.\n");
    return 0; // Return 0 for successful initialization
}

static void __exit hello_exit(void) {
    printk(KERN_INFO "Goodbye, World! The kernel module is exiting.\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("XYZ");
MODULE_DESCRIPTION("A simple Hello World kernel module.");
MODULE_VERSION("1.0");
