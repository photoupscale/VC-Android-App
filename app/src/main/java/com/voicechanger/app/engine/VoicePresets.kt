package com.voicechanger.app.engine

data class VoiceParams(
    val pitchSemitones: Float,
    val formantRatio: Float,
    val brightnessDb: Float = 0f,
    val breathiness: Float = 0f,
    val mix: Float = 1f,
    /** Scales pitch movement around the speaker's average; 1 = unchanged. */
    val intonation: Float = 1f,
    /**
     * If > 0, the speaker's average pitch is moved to this many Hz and
     * [pitchSemitones] is ignored, so every speaker lands in the same range.
     */
    val targetHz: Float = 0f,
    /** Tone-matching EQ from a voice sample, [VoiceMatcher.EQ_BANDS] gains in dB. Null = flat. */
    val eqDb: List<Float>? = null,
)

enum class VoiceCategory(val title: String) {
    MaleToFemale("Male to female"),
    FemaleToMale("Female to male"),
    Fun("Fun"),
}

data class VoicePreset(
    val id: String,
    val name: String,
    val description: String,
    val category: VoiceCategory,
    val params: VoiceParams,
)

/**
 * Starting points tuned around typical speaking ranges: adult male ~85-155 Hz,
 * adult female ~165-255 Hz, with female vocal tracts ~15-20% shorter. Pitch and
 * formants move together but not equally (roughly 3% formant per semitone),
 * which is what keeps them sounding human. Female voices also get a touch of
 * breathiness, which real female voices have and shifted male voices lack.
 */
object VoicePresets {
    const val CUSTOM_ID = "custom"

    // Women's speech moves around in pitch more than men's; "intonation" widens or
    // narrows that movement and is a big part of why a shifted voice sounds real.
    // Women's and men's voices aim at a pitch in Hz rather than a fixed shift: a
    // fixed +5 semitones takes a 110 Hz man only to ~150 Hz, which still sounds male.
    private fun female(id: String, name: String, description: String, hz: Float, formant: Float, bright: Float, breath: Float, intonation: Float = 1.2f) =
        VoicePreset(id, name, description, VoiceCategory.MaleToFemale, VoiceParams(0f, formant, bright, breath, intonation = intonation, targetHz = hz))

    private fun male(id: String, name: String, description: String, hz: Float, formant: Float, bright: Float, breath: Float = 0f) =
        VoicePreset(id, name, description, VoiceCategory.FemaleToMale, VoiceParams(0f, formant, bright, breath, intonation = 0.85f, targetHz = hz))

    private fun funVoice(id: String, name: String, description: String, pitch: Float, formant: Float, bright: Float, breath: Float = 0f) =
        VoicePreset(id, name, description, VoiceCategory.Fun, VoiceParams(pitch, formant, bright, breath))

    val all = listOf(
        // Male -> female: 41 voices, from low alto to light soprano.
        female("f_cute", "Cute girl", "Young, sweet and smooth, like a phone prank voice", 222f, 1.20f, -1.5f, 0.05f, 1.1f),
        female("f_soft", "Soft", "Natural, gentle adult woman", 215f, 1.20f, 0.75f, 0.09f),
        female("f_sweet", "Sweet", "Friendly and warm, a smile in the voice", 231f, 1.22f, 1f, 0.10f, 1.3f),
        female("f_young", "Young", "Lighter and brighter, early twenties", 247f, 1.25f, 1.25f, 0.07f, 1.3f),
        female("f_teen", "Teen", "Light, high and quick", 263f, 1.28f, 1.5f, 0.06f, 1.3f),
        female("f_college", "College", "Casual, clear student voice", 239f, 1.23f, 1f, 0.07f, 1.3f),
        female("f_mature", "Mature", "Lower, warmer adult woman", 199f, 1.16f, 0.25f, 0.07f, 1.15f),
        female("f_elegant", "Elegant", "Smooth, composed and polished", 207f, 1.18f, 0.5f, 0.06f, 1.15f),
        female("f_husky", "Husky", "Low, smoky alto", 183f, 1.14f, -1f, 0.15f, 1.1f),
        female("f_smoky", "Smoky", "Dark and relaxed, late night radio", 191f, 1.14f, -1.5f, 0.17f, 1.1f),
        female("f_breathy", "Breathy", "Soft and airy, close to the mic", 215f, 1.19f, 0.5f, 0.20f),
        female("f_alto", "Warm alto", "Rich, low female voice", 191f, 1.15f, 0f, 0.10f, 1.15f),
        female("f_deep_alto", "Deep alto", "The lowest natural female range", 175f, 1.14f, -0.5f, 0.11f, 1.1f),
        female("f_cheerful", "Cheerful", "Bright and energetic", 247f, 1.24f, 1.5f, 0.05f, 1.3f),
        female("f_shy", "Shy", "Quiet, soft and a little hesitant", 231f, 1.21f, 0.25f, 0.16f, 1.1f),
        female("f_calm", "Calm", "Soothing and unhurried", 207f, 1.17f, 0f, 0.11f, 1.1f),
        female("f_gentle", "Gentle", "Kind and tender", 223f, 1.20f, 0.5f, 0.12f, 1.2f),
        female("f_crisp", "Crisp", "Clear, precise, professional", 215f, 1.19f, 1.25f, 0.04f, 1.2f),
        female("f_confident", "Confident", "Firm and assured", 199f, 1.17f, 0.75f, 0.04f, 1.2f),
        female("f_host", "Radio host", "Polished broadcast voice", 207f, 1.16f, 0.75f, 0.05f, 1.3f),
        female("f_narrator", "Narrator", "Even, storytelling voice", 199f, 1.16f, 0.25f, 0.07f, 1.3f),
        female("f_auntie", "Auntie", "Older, warm and motherly", 183f, 1.14f, 0f, 0.09f, 1.2f),
        female("f_lively", "Lively", "Expressive and animated", 239f, 1.24f, 1.25f, 0.06f, 1.3f),
        female("f_petite", "Petite", "Small, light and delicate", 255f, 1.28f, 1f, 0.09f, 1.3f),
        female("f_soprano", "Light soprano", "High and clear", 271f, 1.28f, 1.5f, 0.06f, 1.3f),
        female("f_bubbly", "Bubbly", "Giggly, upbeat and playful", 255f, 1.26f, 1.5f, 0.06f, 1.3f),
        female("f_romantic", "Romantic", "Low, soft and intimate", 207f, 1.18f, 0.25f, 0.17f, 1.2f),
        female("f_whisper", "Whispery", "Very breathy, almost a whisper", 215f, 1.19f, 0.5f, 0.28f, 1.1f),
        female("f_office", "Office", "Polite, everyday working woman", 215f, 1.19f, 0.75f, 0.06f, 1.2f),
        female("f_teacher", "Teacher", "Clear, patient and expressive", 215f, 1.18f, 0.75f, 0.05f, 1.3f),
        female("f_nurse", "Caring", "Warm, reassuring and kind", 215f, 1.19f, 0.25f, 0.10f, 1.25f),
        female("f_bride", "Graceful", "Light, soft and graceful", 231f, 1.22f, 0.75f, 0.11f, 1.2f),
        female("f_singer", "Singer", "Bright, resonant speaking voice", 231f, 1.21f, 1.25f, 0.07f, 1.3f),
        female("f_model", "Glamour", "Smooth, confident and a little low", 199f, 1.17f, 0.5f, 0.12f, 1.2f),
        female("f_village", "Homely", "Plain, natural, everyday voice", 207f, 1.18f, 0f, 0.07f, 1.25f),
        female("f_city", "City girl", "Quick, bright and modern", 239f, 1.23f, 1.25f, 0.06f, 1.3f),
        female("f_sister", "Little sister", "Young and lively, mid teens", 263f, 1.27f, 1.25f, 0.07f, 1.3f),
        female("f_mother", "Mother", "Warm, settled and caring", 191f, 1.15f, 0.25f, 0.09f, 1.2f),
        female("f_grandma", "Grandmother", "Older, softer and slower", 183f, 1.14f, -0.5f, 0.12f, 1.15f),
        female("f_bold", "Bold", "Strong, loud and direct", 199f, 1.16f, 1f, 0.03f, 1.3f),
        female("f_dreamy", "Dreamy", "Soft, slow and airy", 223f, 1.21f, 0.5f, 0.21f, 1.15f),

        // Female -> male: 4 voices.
        male("m_deep", "Deep", "Low, resonant adult man", 100f, 0.84f, -2f),
        male("m_warm", "Warm", "Relaxed, everyday adult man", 115f, 0.87f, -1f),
        male("m_young", "Young", "Lighter teen or early twenties", 130f, 0.90f, 0f),
        male("m_mature", "Mature", "Older, settled voice", 108f, 0.83f, -1f, 0.08f),

        // Fun
        funVoice("x_child", "Child", "Small child", 9f, 1.30f, 2f, 0.05f),
        funVoice("x_giant", "Giant", "Huge, slow-sounding voice", -10f, 0.74f, -4f),
        funVoice("x_chipmunk", "Chipmunk", "Classic sped-up cartoon", 11f, 1.05f, 2f),
        funVoice("x_monster", "Monster", "Dark and growly", -12f, 0.70f, -5f, 0.25f),
    )

    // Men's voices removed in 0.4.0 map to their closest remaining one.
    private val renamed = mapOf("m_baritone" to "m_deep", "m_husky" to "m_deep", "m_calm" to "m_warm", "m_clear" to "m_young")

    fun byId(id: String): VoicePreset? {
        val current = renamed[id] ?: id
        return all.firstOrNull { it.id == current }
    }
}
