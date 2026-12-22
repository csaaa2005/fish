package net.geektone.fishscreen

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.SocketTimeoutException

data class FishDevice(
    val ip: String,
    val port: Int,
    val name: String,
    val version: String
)

/**
 * UDP 7000 广播发现。
 * 发送 "FISH_DISCOVER"（广播），设备单播回 "FISHDEV fish-screen <ip> <port> <ver>\n"。
 */
object Discovery {
    const val UDP_PORT = 7000

    suspend fun discover(waitMs: Long = 2200): FishDevice? = withContext(Dispatchers.IO) {
        var found: FishDevice? = null
        var sock: DatagramSocket? = null
        try {
            sock = DatagramSocket()
            sock.broadcast = true
            sock.soTimeout = 300
            val msg = "FISH_DISCOVER".toByteArray()
            val bcast = InetAddress.getByName("255.255.255.255")
            val deadline = System.currentTimeMillis() + waitMs
            var nextSend = 0L
            while (System.currentTimeMillis() < deadline && found == null) {
                if (System.currentTimeMillis() >= nextSend) {
                    try {
                        sock.send(DatagramPacket(msg, msg.size, bcast, UDP_PORT))
                    } catch (_: Exception) {
                    }
                    nextSend = System.currentTimeMillis() + 700
                }
                val buf = ByteArray(256)
                val pkt = DatagramPacket(buf, buf.size)
                try {
                    sock.receive(pkt)
                    val text = String(buf, 0, pkt.length).trim()
                    if (text.startsWith("FISHDEV ")) {
                        val t = text.split(' ')
                        if (t.size >= 5) {
                            found = FishDevice(
                                ip = t[2],
                                port = t[3].toIntOrNull() ?: 8888,
                                name = t[1],
                                version = t[4]
                            )
                        }
                    }
                } catch (_: SocketTimeoutException) {
                }
            }
        } catch (_: Exception) {
        } finally {
            try {
                sock?.close()
            } catch (_: Exception) {
            }
        }
        found
    }
}
