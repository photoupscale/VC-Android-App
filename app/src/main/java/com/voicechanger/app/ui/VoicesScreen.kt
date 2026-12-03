package com.voicechanger.app.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.voicechanger.app.engine.VoiceCategory
import com.voicechanger.app.engine.VoicePreset
import com.voicechanger.app.engine.VoicePresets
import java.util.Locale

@Composable
fun VoicesScreen(vm: MainViewModel, requireMic: (() -> Unit) -> Unit, modifier: Modifier = Modifier) {
    val s by vm.settings.collectAsState()
    val monitoring by vm.monitoring.collectAsState()

    LazyColumn(
        modifier.fillMaxSize(),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        item {
            Text("Voices", style = MaterialTheme.typography.headlineMedium)
            Text(
                "Pick the voice used in calls and voice notes. Put on headphones and tap Listen to hear yourself.",
                style = MaterialTheme.typography.bodySmall,
            )
            val label = if (monitoring) "Stop listening" else "Listen with headphones"
            if (monitoring) {
                OutlinedButton(onClick = vm::toggleMonitor, modifier = Modifier.padding(top = 8.dp)) { Text(label) }
            } else {
                Button(onClick = { requireMic(vm::toggleMonitor) }, modifier = Modifier.padding(top = 8.dp)) { Text(label) }
            }
        }
        item { MyVoicesSection(vm, requireMic) }
        VoiceCategory.entries.forEach { category ->
            val presets = VoicePresets.all.filter { it.category == category }
            item {
                Text(
                    "${category.title} (${presets.size})",
                    style = MaterialTheme.typography.titleMedium,
                    modifier = Modifier.padding(top = 12.dp),
                )
            }
            items(presets, key = { it.id }) { preset ->
                PresetCard(preset, selected = s.presetId == preset.id) { vm.selectPreset(preset.id) }
            }
        }
        item {
            Text("Custom", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 12.dp))
            val selected = s.presetId == VoicePresets.CUSTOM_ID
            Card(
                modifier = Modifier.fillMaxWidth().clickable { vm.selectPreset(VoicePresets.CUSTOM_ID) },
                border = if (selected) BorderStroke(2.dp, MaterialTheme.colorScheme.primary) else null,
            ) {
                Column(Modifier.padding(16.dp)) {
                    val c = s.custom
                    LabeledSlider("Voice pitch", "%.0f Hz".format(Locale.US, c.targetHz), c.targetHz, 90f..320f) {
                        vm.setCustom(c.copy(targetHz = it))
                    }
                    Text(
                        "Women usually speak at 190 to 260 Hz, men at 100 to 130 Hz. Your own pitch is detected while you talk.",
                        style = MaterialTheme.typography.bodySmall,
                    )
                    LabeledSlider("Formant", "x%.2f".format(Locale.US, c.formantRatio), c.formantRatio, 0.7f..1.4f) {
                        vm.setCustom(c.copy(formantRatio = it))
                    }
                    LabeledSlider("Brightness", "%+.1f dB".format(Locale.US, c.brightnessDb), c.brightnessDb, -6f..6f) {
                        vm.setCustom(c.copy(brightnessDb = it))
                    }
                    LabeledSlider("Breathiness", "%.0f%%".format(Locale.US, c.breathiness * 100), c.breathiness, 0f..0.6f) {
                        vm.setCustom(c.copy(breathiness = it))
                    }
                    LabeledSlider("Expressiveness", "x%.2f".format(Locale.US, c.intonation), c.intonation, 0.7f..1.6f) {
                        vm.setCustom(c.copy(intonation = it))
                    }
                    Text(
                        "Tip: for a woman's voice use formant 1.15 to 1.25 and keep breathiness low. Expressiveness around 1.1 to 1.3 sounds most natural.",
                        style = MaterialTheme.typography.bodySmall,
                    )
                }
            }
        }
    }
}

@Composable
private fun PresetCard(preset: VoicePreset, selected: Boolean, onClick: () -> Unit) {
    Card(
        modifier = Modifier.fillMaxWidth().clickable(onClick = onClick),
        border = if (selected) BorderStroke(2.dp, MaterialTheme.colorScheme.primary) else null,
    ) {
        Column(Modifier.padding(16.dp)) {
            Text(preset.name, style = MaterialTheme.typography.titleSmall)
            Text(preset.description, style = MaterialTheme.typography.bodySmall)
        }
    }
}

@Composable
private fun LabeledSlider(
    label: String,
    value: String,
    current: Float,
    range: ClosedFloatingPointRange<Float>,
    onChange: (Float) -> Unit,
) {
    Text("$label: $value", style = MaterialTheme.typography.bodyMedium)
    Slider(value = current, onValueChange = onChange, valueRange = range)
}
