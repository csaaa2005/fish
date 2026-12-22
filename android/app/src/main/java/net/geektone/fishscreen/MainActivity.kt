package net.geektone.fishscreen

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.PixelFormat
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.Image
import android.media.ImageReader
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.ByteArrayOutputStream
import java.util.concurrent.atomic.AtomicBoolean

private val C_BG = Color(0xFF0A0E14)
private val C_FG = Color(0xFFE6EDF3)
private val C_DIM = Color(0xFF9AA7B4)
private val C_ACC = Color(0xFF00FF9D)
private val C_CARD = Color(0xFF111823)

private val SPECIES = listOf(
    "布尔灯鱼", "堆栈水母", "黄金溢出指针", "碎片小虾", "灯笼死锁鱼", "利维坦GC巨鲸", "像素河豚",
    "寄存器寄居蟹", "频闪蝴蝶鱼", "几何折纸鳐", "薛定谔猫鱼", "边界回声鱼", "游标鹦嘴鱼",
    "链路海鳝", "位面刺尾鱼", "矢量翻车鱼", "键帽虾虎鱼", "指令飞鱼", "断层斧腹鱼", "镜栅玻璃鱿",
    "热端甲鲶", "冒号海马", "中断狮子鱼", "收发长吻鱼", "空格比目鱼", "校验箱鲀", "反相刀鱼",
    "时钟皇带鱼"
)

private val SIZES = listOf("幼体", "小", "中", "大", "成体")

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent { FishRoot(this) }
    }
}

private fun parseVer(s: String?): String {
    if (s == null) return ""
    for (line in s.split('\n')) {
        val t = line.trim()
        if (t.startsWith("FISHVER ")) return t.substring(8).trim()
    }
    return ""
}

private fun shortMsg(s: String?): String {
    if (s == null) return "超时/失败"
    return s.replace("#END", "").trim().replace('\n', ' ')
}

data class FishRow(val slot: Int, val species: Int, val size: Int, val colour: Int)

private fun parseFishList(s: String): List<FishRow> {
    val out = ArrayList<FishRow>()
    var started = false
    for (line in s.split('\n')) {
        val t = line.trim()
        if (t == "FISHL") {
            started = true
            continue
        }
        if (!started) continue
        if (t.isEmpty() || t.startsWith("#")) continue
        val p = t.split(' ')
        if (p.size >= 4) {
            val a = p[0].toIntOrNull()
            val b = p[1].toIntOrNull()
            val c = p[2].toIntOrNull()
            val d = p[3].toIntOrNull()
            if (a != null && b != null && c != null && d != null) out.add(FishRow(a, b, c, d))
        }
    }
    return out
}

@Composable
fun FishRoot(activity: ComponentActivity) {
    val client = remember { FishClient() }
    var status by remember { mutableStateOf("正在用 WiFi 广播寻找鱼缸…") }
    var version by remember { mutableStateOf("") }
    var connected by remember { mutableStateOf(false) }
    var tab by remember { mutableIntStateOf(0) }

    DisposableEffect(Unit) {
        onDispose { client.close() }
    }

    // 自动：WiFi 广播发现 → 找到就连接（不选连接方式，也不用 USB）
    LaunchedEffect(Unit) {
        while (isActive) {
            if (!client.connected) {
                connected = false
                status = "WiFi 广播搜索中…（手机需连在同一个 WiFi）"
                val d = Discovery.discover(2200)
                if (d != null) {
                    status = "发现 ${d.ip}:${d.port}，连接中…"
                    if (client.connect(d.ip, d.port)) {
                        val r = client.cfg("VER")
                        version = parseVer(r)
                        connected = true
                        status = "已连接 ${d.ip}:${d.port}"
                    } else {
                        status = "连接 ${d.ip} 失败，继续搜索…"
                        delay(800)
                    }
                }
            } else {
                delay(1500)
            }
        }
    }

    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = C_ACC, onPrimary = C_BG,
            background = C_BG, onBackground = C_FG,
            surface = C_CARD, onSurface = C_FG
        )
    ) {
        Column(
            Modifier
                .fillMaxSize()
                .background(C_BG)
                .statusBarsPadding()
                .padding(14.dp)
        ) {
            Text("Fish 副屏", color = C_ACC, fontSize = 22.sp, fontWeight = FontWeight.Bold)
            Text(status, color = C_DIM, fontSize = 13.sp)
            if (version.isNotEmpty()) Text("设备固件 $version", color = C_DIM, fontSize = 12.sp)
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                TabBtn("鱼缸", tab == 0) { tab = 0 }
                TabBtn("设置", tab == 1) { tab = 1 }
                TabBtn("投屏", tab == 2) { tab = 2 }
            }
            Spacer(Modifier.height(10.dp))
            when (tab) {
                0 -> FishTab(client, connected)
                1 -> SettingsTab(client, connected)
                else -> MirrorTab(activity, client, connected)
            }
        }
    }
}

@Composable
fun TabBtn(text: String, on: Boolean, onClick: () -> Unit) {
    if (on) Button(onClick = onClick) { Text(text) } else OutlinedButton(onClick = onClick) { Text(text) }
}

@Composable
fun PickerRow(label: String, value: String, onDelta: (Int) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text("$label：", color = C_DIM, fontSize = 13.sp)
        TextButton(onClick = { onDelta(-1) }) { Text("◀") }
        Text(value, color = C_FG, fontSize = 14.sp)
        TextButton(onClick = { onDelta(1) }) { Text("▶") }
    }
}

@Composable
fun FishTab(client: FishClient, connected: Boolean) {
    val scope = rememberCoroutineScope()
    var list by remember { mutableStateOf("") }
    var msg by remember { mutableStateOf("") }
    var sp by remember { mutableIntStateOf(0) }
    var sz by remember { mutableIntStateOf(2) }
    var col by remember { mutableIntStateOf(0) }

    fun refresh() {
        scope.launch { list = client.cfg("FISHLIST") ?: "（读取失败）" }
    }

    LaunchedEffect(connected) { if (connected) refresh() }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = { refresh() }, enabled = connected) { Text("刷新鱼列表") }
            Button(onClick = {
                scope.launch { msg = shortMsg(client.cfg("FEED 0")) }
            }, enabled = connected) { Text("喂食") }
        }
        if (msg.isNotEmpty()) Text(msg, color = C_DIM, fontSize = 12.sp)

        Spacer(Modifier.height(10.dp))
        Text("鱼列表", color = C_FG, fontWeight = FontWeight.Bold)
        val rows = parseFishList(list)
        if (rows.isEmpty()) {
            Text(if (list.isEmpty()) "（连接后加载）" else "（空缸）", color = C_DIM)
        }
        rows.forEach { f ->
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    "槽 ${f.slot}  ${SPECIES.getOrElse(f.species) { "鱼${f.species}" }}  " +
                        "${SIZES.getOrElse(f.size) { "${f.size}" }}  色${f.colour}",
                    color = C_FG, fontSize = 13.sp, modifier = Modifier.weight(1f)
                )
                TextButton(onClick = {
                    scope.launch {
                        msg = shortMsg(client.cfg("FISHDEL ${f.slot}"))
                        refresh()
                    }
                }) { Text("删除") }
            }
        }

        Spacer(Modifier.height(12.dp))
        Text("加鱼", color = C_FG, fontWeight = FontWeight.Bold)
        PickerRow("种类", SPECIES.getOrElse(sp) { "$sp" }) { d ->
            sp = (sp + d + SPECIES.size) % SPECIES.size
        }
        PickerRow("大小", SIZES.getOrElse(sz) { "$sz" }) { d ->
            sz = (sz + d + SIZES.size) % SIZES.size
        }
        PickerRow("颜色", "$col") { d -> col = (col + d + 3) % 3 }
        Button(onClick = {
            scope.launch {
                msg = shortMsg(client.cfg("FISH $sp $sz $col"))
                refresh()
            }
        }, enabled = connected) { Text("加入鱼缸") }
    }
}

@Composable
fun SettingsTab(client: FishClient, connected: Boolean) {
    val scope = rememberCoroutineScope()
    var msg by remember { mutableStateOf("") }
    var mus by remember { mutableIntStateOf(50) }
    var asr by remember { mutableIntStateOf(50) }

    fun cmd(c: String) {
        scope.launch { msg = shortMsg(client.cfg(c)) }
    }

    suspend fun loadSens() {
        val r = client.cfg("SENSGET")
        if (r != null) {
            val m = Regex("SENS (\\d+) (\\d+)").find(r)
            if (m != null) {
                mus = m.groupValues[1].toInt()
                asr = m.groupValues[2].toInt()
            }
        }
    }

    LaunchedEffect(connected) { if (connected) loadSens() }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
        Text("显示", color = C_FG, fontWeight = FontWeight.Bold)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("形态  ", color = C_DIM, fontSize = 13.sp)
            for ((i, n) in listOf("字符", "轮廓", "像素").withIndex()) {
                OutlinedButton(onClick = { cmd("FORM ${i + 1}") }, enabled = connected) { Text(n) }
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("区域  ", color = C_DIM, fontSize = 13.sp)
            for (i in 0..3) {
                OutlinedButton(onClick = { cmd("REGION $i") }, enabled = connected) { Text("$i") }
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("速度  ", color = C_DIM, fontSize = 13.sp)
            for (i in 0..4) {
                OutlinedButton(onClick = { cmd("SPEED $i") }, enabled = connected) { Text("$i") }
            }
        }

        Spacer(Modifier.height(8.dp))
        Text("麦克风", color = C_FG, fontWeight = FontWeight.Bold)
        Row(verticalAlignment = Alignment.CenterVertically) {
            OutlinedButton(onClick = { cmd("MIC 1") }, enabled = connected) { Text("声控开") }
            OutlinedButton(onClick = { cmd("MIC 0") }, enabled = connected) { Text("声控关") }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("阈值  ", color = C_DIM, fontSize = 13.sp)
            for (v in listOf(300, 600, 900, 1500, 2500)) {
                OutlinedButton(onClick = { cmd("MICTH $v") }, enabled = connected) { Text("$v") }
            }
        }

        Spacer(Modifier.height(8.dp))
        Text("音乐灵敏度：$mus", color = C_FG, fontSize = 13.sp)
        Slider(
            value = mus.toFloat(),
            onValueChange = { mus = it.toInt() },
            valueRange = 0f..100f,
            onValueChangeFinished = { scope.launch { client.cfg("MUSSENS $mus") } },
            enabled = connected
        )
        Text("语音灵敏度：$asr", color = C_FG, fontSize = 13.sp)
        Slider(
            value = asr.toFloat(),
            onValueChange = { asr = it.toInt() },
            valueRange = 0f..100f,
            onValueChangeFinished = { scope.launch { client.cfg("ASRSENS $asr") } },
            enabled = connected
        )
        OutlinedButton(onClick = { scope.launch { loadSens() } }, enabled = connected) { Text("重新读取灵敏度") }

        if (msg.isNotEmpty()) Text(msg, color = C_DIM, fontSize = 12.sp)
    }
}

private fun imageToJpeg(img: Image): ByteArray? {
    val plane = img.planes[0]
    val buf = plane.buffer
    buf.rewind()
    val rowPadding = plane.rowStride - plane.pixelStride * img.width
    val w2 = img.width + rowPadding / plane.pixelStride
    val bmp = Bitmap.createBitmap(w2, img.height, Bitmap.Config.ARGB_8888)
    bmp.copyPixelsFromBuffer(buf)
    val bmp2 = if (w2 != img.width) Bitmap.createBitmap(bmp, 0, 0, img.width, img.height) else bmp
    val bos = ByteArrayOutputStream()
    bmp2.compress(Bitmap.CompressFormat.JPEG, 70, bos)
    return bos.toByteArray()
}

@Composable
fun MirrorTab(activity: ComponentActivity, client: FishClient, connected: Boolean) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var mirroring by remember { mutableStateOf(false) }
    var msg by remember { mutableStateOf("手机屏幕 → 鱼缸。点“开始投屏”，允许录屏；设备需用 UP/DN 切到 Screen mirror 模式。") }
    var vd by remember { mutableStateOf<VirtualDisplay?>(null) }
    var reader by remember { mutableStateOf<ImageReader?>(null) }
    var projection by remember { mutableStateOf<MediaProjection?>(null) }
    val busy = remember { AtomicBoolean(false) }

    fun stop() {
        try { vd?.release() } catch (_: Exception) {}
        try { reader?.close() } catch (_: Exception) {}
        try { projection?.stop() } catch (_: Exception) {}
        vd = null
        reader = null
        projection = null
        try { context.stopService(Intent(context, MirrorService::class.java)) } catch (_: Exception) {}
        mirroring = false
        msg = "已停止投屏"
    }

    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { res ->
        if (res.resultCode == Activity.RESULT_OK && res.data != null) {
            try {
                val mpm = context.getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
                val mp = mpm.getMediaProjection(res.resultCode, res.data!!)
                if (mp == null) {
                    msg = "无法获取录屏权限"
                } else {
                    val r = ImageReader.newInstance(240, 240, PixelFormat.RGBA_8888, 2)
                    val handler = Handler(Looper.getMainLooper())
                    r.setOnImageAvailableListener({ ir ->
                        val img = ir.acquireLatestImage()
                        if (img != null) {
                            try {
                                if (busy.compareAndSet(false, true)) {
                                    val jpg = imageToJpeg(img)
                                    if (jpg != null) {
                                        scope.launch {
                                            try {
                                                client.sendJpeg(jpg, 240, 240)
                                            } finally {
                                                busy.set(false)
                                            }
                                        }
                                    } else {
                                        busy.set(false)
                                    }
                                }
                            } catch (_: Exception) {
                                busy.set(false)
                            } finally {
                                img.close()
                            }
                        }
                    }, handler)
                    val display = mp.createVirtualDisplay(
                        "fish-screen", 240, 240, 160,
                        DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                        r.surface, null, handler
                    )
                    projection = mp
                    reader = r
                    vd = display
                    mirroring = true
                    msg = "投屏中…（设备切到 Screen mirror 模式）"
                }
            } catch (e: Exception) {
                msg = "开始投屏失败：${e.message}"
            }
        } else {
            try { context.stopService(Intent(context, MirrorService::class.java)) } catch (_: Exception) {}
            msg = "未授权录屏"
        }
    }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
        Text(msg, color = C_DIM, fontSize = 13.sp)
        Spacer(Modifier.height(10.dp))
        Button(onClick = {
            if (mirroring) {
                stop()
            } else {
                try {
                    context.startForegroundService(Intent(context, MirrorService::class.java))
                    val mpm = context.getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
                    launcher.launch(mpm.createScreenCaptureIntent())
                } catch (e: Exception) {
                    msg = "启动失败：${e.message}"
                }
            }
        }, enabled = connected || mirroring) {
            Text(if (mirroring) "停止投屏" else "开始投屏")
        }
    }
}
