// What BTstack should contain; explained in its manual. The values about the controller fit the
// CYW43439.
#pragma once
#define HAVE_EMBEDDED_TIME_MS
#define HAVE_ASSERT
#define ENABLE_LOG_ERROR
#define ENABLE_PRINTF_HEXDUMP
#define ENABLE_LE_PERIPHERAL
#define ENABLE_LE_SECURE_CONNECTIONS
#define ENABLE_MICRO_ECC_FOR_LE_SECURE_CONNECTIONS
#define ENABLE_SOFTWARE_AES128
#define HCI_RESET_RESEND_TIMEOUT_MS  1000
#define HCI_ACL_PAYLOAD_SIZE         1021  // one 3-DH5 packet; the packet rings hold 4 KB
#define HCI_ACL_CHUNK_SIZE_ALIGNMENT 4
// The firmware may only send what fits into its ring
#define ENABLE_HCI_CONTROLLER_TO_HOST_FLOW_CONTROL
#define HCI_HOST_ACL_PACKET_LEN                   1024
#define HCI_HOST_ACL_PACKET_NUM                   3
#define HCI_HOST_SCO_PACKET_LEN                   120
#define HCI_HOST_SCO_PACKET_NUM                   3
#define MAX_NR_CONTROLLER_ACL_BUFFERS             3
#define MAX_NR_CONTROLLER_SCO_PACKETS             3
#define MAX_NR_HCI_CONNECTIONS                    2
#define MAX_NR_L2CAP_CHANNELS                     4
#define MAX_NR_L2CAP_SERVICES                     3
#define MAX_NR_RFCOMM_MULTIPLEXERS                1
#define MAX_NR_RFCOMM_SERVICES                    1
#define MAX_NR_RFCOMM_CHANNELS                    1
#define MAX_NR_SERVICE_RECORD_ITEMS               2
#define MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 2
#define MAX_NR_GATT_CLIENTS                       0
#define MAX_ATT_DB_SIZE                           256
#define MAX_NR_SM_LOOKUP_ENTRIES                  3
#define MAX_NR_WHITELIST_ENTRIES                  4
#define MAX_NR_LE_DEVICE_DB_ENTRIES               4
#define NVM_NUM_DEVICE_DB_ENTRIES                 4
#define NVM_NUM_LINK_KEYS                         4
