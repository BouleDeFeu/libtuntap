Regression Testing
==================

Device creation
---------------

  - tap_start_any: Create a tapN device
  - tun_start_any: Create a tunN device
  - tap_start_unit0: Create a tap0 device
  - tun_start_unit0: Create a tun0 device
  - tap_start_twice: Double create a tapN device
  - start_invalid_mode: Create a device with a wrong type
  - tun_start_invalid_id: Create a device with a wrong number

MTU
---

  - tap_set_get_mtu: Create a tapN device and set its mtu to 1400
  - tun_set_get_mtu: Create a tunN device and set its mtu to 1400

Hardware address
----------------

  - tap_set_get_hwaddr: Create a tapN device and set its MAC address to 54:1a:13:ef:b6:b5
  - tun_set_hwaddr: Create a tunN device and set its MAC address to 54:1a:13:ef:b6:b5
  - tap_set_hwaddr_random: Create a tapN device and set its MAC address to random
  - tun_set_hwaddr_random: Create a tunN device and set its MAC address to random
  - tap_get_hwaddr_nonzero: Create a tapN device and check its pre-existing MAC address

Interface state and IP addresses
--------------------------------

  - tap_up: Create a tapN device and turn it up
  - tun_up: Create a tunN device and turn it up
  - tap_up_set_ipv4: Create a tapN device, turn it up and set its IPv4 address
  - tun_up_set_ipv4: Create a tunN device, turn it up and set its IPv4 address
  - tap_up_set_ipv6: Create a tapN device, turn it up and set its IPv6 address
  - tun_up_set_ipv6: Create a tunN device, turn it up and set its IPv6 address
  - tap_set_ipv4_up: Create a tapN device, set its IPv4 address and turn it up
  - tun_set_ipv4_up: Create a tunN device, set its IPv4 address and turn it up
  - tap_set_ipv6_up: Create a tapN device, set its IPv6 address and turn it up
  - tun_set_ipv6_up: Create a tunN device, set its IPv6 address and turn it up

Invalid IP configuration
------------------------

  - tap_set_ip_null: Create a tapN device and set its IP address to NULL
  - tun_set_ip_null: Create a tunN device and set its IP address to NULL
  - tap_set_ip_negative_netmask: Create a tapN device and set its netmask to a negative value
  - tun_set_ip_negative_netmask: Create a tunN device and set its netmask to a negative value
  - tap_set_ip_invalid_addr: Create a tapN device and set its IP address to a dumb value
  - tun_set_ip_invalid_addr: Create a tunN device and set its IP address to a dumb value
  - TODO ~~Create a tapN device and set its netmask to a dumb value~~
  - TODO ~~Create a tunN device and set its netmask to a dumb value~~

Persistence
-----------

  - tap_persist_destroy: Create a tap0 persistent device and destroy it
  - tun_persist_destroy: Create a tun0 persistent device and destroy it
  - tap_persist_release: Create a tap0 persistent device and release it
  - tun_persist_release: Create a tun1 persistent device and release it

Logging
-------

  - log_callback: Set a log callback and generate an error
  - RETIRED ~~log_callback_levels: Set a log callback and generate all possible error levels~~

Debug mode
----------

  - tap_set_debug: Enable debug for a tap device
  - tun_set_debug: Enable debug for a tun device

Interface name and description
------------------------------

  - tap_set_ifname: Set a new name to an interface
  - tap_set_ifname_null: Set a NULL name to an interface
  - tap_set_ifname_too_long: Set a name of more than IF_NAMESIZE to an interface
  - tap_set_descr: Set a description to an interface
  - tap_set_descr_null: Set a NULL description to an interface
  - tap_set_get_descr: Set a description to an interface and check it

Integration
-----------

  - tun_icmp_echo: Create a tun device and ping a peer address through it,
    answering echo requests in userspace (needs root/administrator)
