package net.geektone.fishscreen

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** FISH 帧协议：18 字节小端头 + payload，与固件 video_proto.h 一致。 */
object FishProto {
    const val ACK = 0xA5
    const val TYPE_JPEG = 1
    const val TYPE_CFG = 3
    const val TYPE_OTA = 4
    const val TYPE_SPRITE = 5
    const val TYPE_VIDEO = 6
    /** assets 分区 0x8000 之后可用大小（与固件 VIDEO_FLASH_MAX 一致） */
    const val MAX_VIDEO_TOTAL = 0xBD8000

    fun frame(type: Int, payload: ByteArray, width: Int = 0, height: Int = 0, seq: Int = 0): ByteArray {
        val b = ByteBuffer.allocate(18 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        b.put(byteArrayOf('F'.code.toByte(), 'I'.code.toByte(), 'S'.code.toByte(), 'H'.code.toByte()))
        b.put(1)
        b.put(type.toByte())
        b.putShort(width.toShort())
        b.putShort(height.toShort())
        b.putInt(seq)
        b.putInt(payload.size)
        b.put(payload)
        return b.array()
    }

    fun cfg(cmd: String, seq: Int = 0): ByteArray = frame(TYPE_CFG, cmd.toByteArray(Charsets.UTF_8), seq = seq)
}
