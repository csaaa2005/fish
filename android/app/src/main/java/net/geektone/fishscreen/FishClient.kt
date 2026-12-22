package net.geektone.fishscreen

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException

/** WiFi TCP 8888 连接：发 FISH 帧、等 ACK、CFG 文本读写。 */
class FishClient {
    private var socket: Socket? = null
    private var input: InputStream? = null
    private var output: OutputStream? = null
    private val lock = Mutex()
    private var seq: Int = 0

    val connected: Boolean
        get() = socket?.isConnected == true

    suspend fun connect(ip: String, port: Int = 8888): Boolean = withContext(Dispatchers.IO) {
        close()
        try {
            val s = Socket()
            s.tcpNoDelay = true
            s.connect(InetSocketAddress(ip, port), 3000)
            s.soTimeout = 200
            socket = s
            input = s.getInputStream()
            output = s.getOutputStream()
            true
        } catch (e: Exception) {
            close()
            false
        }
    }

    fun close() {
        try {
            socket?.close()
        } catch (_: Exception) {
        }
        socket = null
        input = null
        output = null
    }

    private fun readByte(i: InputStream): Int =
        try {
            i.read()
        } catch (_: SocketTimeoutException) {
            -1
        }

    private fun waitAck(i: InputStream, timeoutMs: Long): Boolean {
        val end = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < end) {
            if (readByte(i) == FishProto.ACK) return true
        }
        return false
    }

    /**
     * 发一条 CFG 文本命令，读文本回复（到 #END 为止）并吃掉结尾的 ACK(0xA5)。
     * 返回回复文本（包含 #END），超时/断开返回 null。
     */
    suspend fun cfg(cmd: String): String? = withContext(Dispatchers.IO) {
        lock.withLock {
            val o = output
            val i = input
            if (o == null || i == null) return@withLock null
            try {
                seq++
                o.write(FishProto.frame(FishProto.TYPE_CFG, cmd.toByteArray(Charsets.UTF_8), seq = seq))
                o.flush()
                val sb = StringBuilder()
                var gotEnd = false
                val deadline = System.currentTimeMillis() + 5000
                while (System.currentTimeMillis() < deadline) {
                    val v = readByte(i)
                    if (v < 0) continue
                    if (v == FishProto.ACK) continue
                    sb.append(v.toChar())
                    if (sb.endsWith("#END")) {
                        gotEnd = true
                        break
                    }
                }
                if (gotEnd) {
                    // 吃掉 "#END" 后面的 "\n" 和 ACK
                    val d2 = System.currentTimeMillis() + 1500
                    while (System.currentTimeMillis() < d2) {
                        if (readByte(i) == FishProto.ACK) break
                    }
                }
                sb.toString()
            } catch (e: Exception) {
                null
            }
        }
    }

    /** 发任意 type 的帧并等 ACK（视频上传第一片要擦 flash，可给 15 秒）。 */
    suspend fun send(
        type: Int,
        payload: ByteArray,
        w: Int = 0,
        h: Int = 0,
        ackTimeoutMs: Long = 3000
    ): Boolean = withContext(Dispatchers.IO) {
        lock.withLock {
            val o = output
            val i = input
            if (o == null || i == null) return@withLock false
            try {
                seq++
                o.write(FishProto.frame(type, payload, w, h, seq))
                o.flush()
                waitAck(i, ackTimeoutMs)
            } catch (e: Exception) {
                false
            }
        }
    }

    suspend fun sendJpeg(jpeg: ByteArray, w: Int = 240, h: Int = 240): Boolean =
        send(FishProto.TYPE_JPEG, jpeg, w, h, 3000)
}
