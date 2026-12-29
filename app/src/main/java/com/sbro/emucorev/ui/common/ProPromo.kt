// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Insights
import androidx.compose.material.icons.rounded.Palette
import androidx.compose.material.icons.rounded.Star
import androidx.compose.ui.layout.onVisibilityChanged
import com.sbro.emucorev.ui.theme.style.Button
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import android.os.SystemClock
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleStartEffect
import com.sbro.emucorev.core.AppAnalytics
import com.sbro.emucorev.R
import com.sbro.emucorev.core.ProPurchaseManager
import com.sbro.emucorev.core.ProPurchaseTier
import com.sbro.emucorev.core.review.AndroidInAppReviewAttemptStore
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme
import com.sbro.emucorev.ui.theme.neon.NeonRed
import com.sbro.emucorev.ui.theme.neon.NeonYellow
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonCornerAccent
import com.sbro.emucorev.ui.theme.neon.neonShape
import kotlinx.coroutines.delay

/** When Pro is offered: the window over the library and the cards on the screens. Pure so it can be unit tested. */
object ProReminderPolicy {
    private const val HOUR_MS = 60L * 60 * 1000

    /** The pause after the first, second… "Later" in a row. The last one stays: at most one window a day from then on. */
    private val REMINDER_PAUSES_H = longArrayOf(5, 6, 8, 12, 24)

    /** The same for the X of a card. */
    private val CARD_PAUSES_H = longArrayOf(6, 12, 24)

    /** On the first look at the library after a start the window waits this long; coming back from a game is a better moment. */
    const val COLD_START_INTERVAL_MS = 24L * HOUR_MS
    const val REVIEW_COOLDOWN_MS = 5L * 60 * 1000

    /** Nobody is asked by the window right after an answer to a card. */
    const val AFTER_CARD_MS = HOUR_MS

    private fun LongArray.after(dismissStreak: Int): Long = this[(dismissStreak - 1).coerceIn(indices)] * HOUR_MS

    fun intervalMs(dismissStreak: Int): Long = REMINDER_PAUSES_H.after(dismissStreak)

    /** How long the X of a card hides it. */
    fun cardIntervalMs(dismissStreak: Int): Long = CARD_PAUSES_H.after(dismissStreak)

    /** Whether a card is still hidden. A clock that was set back does not hide it for longer than the longest pause. */
    fun isCardHidden(nowMs: Long, hiddenUntilMs: Long): Boolean =
        hiddenUntilMs > nowMs && hiddenUntilMs - nowMs <= CARD_PAUSES_H.last() * HOUR_MS

    fun shouldShow(
        nowMs: Long,
        lastShownAtMs: Long,
        dismissStreak: Int,
        isProUnlocked: Boolean,
        canPurchase: Boolean,
        reviewAttemptAtMs: Long,
        cameBack: Boolean = true,
        cardAnsweredAtMs: Long = 0L
    ): Boolean {
        if (isProUnlocked || !canPurchase) return false
        if (lastShownAtMs == 0L) return false
        if (nowMs - reviewAttemptAtMs in 0 until REVIEW_COOLDOWN_MS) return false
        if (nowMs - cardAnsweredAtMs in 0 until AFTER_CARD_MS) return false
        val pause = intervalMs(dismissStreak)
        return nowMs - lastShownAtMs >= if (cameBack) pause else maxOf(pause, COLD_START_INTERVAL_MS)
    }

    /** What the window tells about: each time another part of Pro. */
    fun variantFor(dismissStreak: Int): ProPromoVariant =
        ProPromoVariant.entries[dismissStreak.coerceAtLeast(0) % ProPromoVariant.entries.size]
}

/** When a card was last answered, for [ProReminderPolicy.AFTER_CARD_MS]; only while the app runs. */
private object ProCardAnswer {
    @Volatile
    var atMs = 0L
}

/** Limits impression events to one per placement per [intervalMs]. Pure so it can be unit tested. */
internal class ProPromoImpressionThrottle(private val intervalMs: Long = DEFAULT_INTERVAL_MS) {
    private val lastLoggedAtMs = HashMap<String, Long>()

    @Synchronized
    fun shouldLog(placement: String, nowMs: Long): Boolean {
        val last = lastLoggedAtMs[placement]
        if (last != null && nowMs - last in 0 until intervalMs) return false
        lastLoggedAtMs[placement] = nowMs
        return true
    }

    companion object {
        const val DEFAULT_INTERVAL_MS = 10L * 60 * 1000
        val shared = ProPromoImpressionThrottle()
    }
}

enum class ProPromoVariant(
    val id: String,
    val icon: ImageVector,
    @StringRes val title: Int,
    @StringRes val body: Int,
    /** Optional image shown instead of [icon] (the library card shows the gold Pro app icon). */
    @DrawableRes val image: Int? = null,
    /** What the window says about this part; the general one has nothing to add. */
    @StringRes val details: Int? = null
) {
    LIBRARY("library", Icons.Rounded.Star, R.string.pro_promo_library_title, R.string.pro_promo_library_body, R.drawable.ic_drawer_app_pro),
    THEMES("themes", Icons.Rounded.Palette, R.string.pro_promo_themes_title, R.string.pro_promo_themes_body, details = R.string.pro_reminder_themes_body),
    PROFILE("profile", Icons.Rounded.Insights, R.string.pro_promo_profile_title, R.string.pro_promo_profile_body, details = R.string.pro_reminder_profile_body)
}

private fun Context.findActivity(): Activity? {
    var current: Context? = this
    while (current is ContextWrapper) {
        if (current is Activity) return current
        current = current.baseContext
    }
    return null
}

@Composable
fun ProPromoCard(
    variant: ProPromoVariant,
    modifier: Modifier = Modifier,
    onLearnMore: (() -> Unit)? = null
) {
    val context = LocalContext.current
    val manager = remember(context) { ProPurchaseManager.getInstance(context.applicationContext) }
    val preferences = remember(context) { AppPreferences(context.applicationContext) }
    val state by manager.state.collectAsState()
    val hiddenUntil by remember(preferences, variant) { preferences.proPromoHiddenUntilFlow(variant.id) }
        .collectAsState(initial = Long.MAX_VALUE)

    if (state.isProUnlocked) return
    if (!(state.isProductAvailable || state.isProductLoading)) return
    // Long.MAX_VALUE: not read yet.
    if (hiddenUntil == Long.MAX_VALUE || ProReminderPolicy.isCardHidden(System.currentTimeMillis(), hiddenUntil)) return

    val price = state.productPrice
    val colors = MaterialTheme.colorScheme
    // Neon theme: cut corners, neon yellow/red frame, corner marks, uppercase title.
    val neon = LocalNeonTheme.current
    val primary = colors.primary
    val gold = Color(0xFFE9B949)
    val shape = neonShape(20.dp)
    val backgroundBrush = Brush.linearGradient(
        colors = listOf(
            primary.copy(alpha = 0.20f),
            colors.surfaceVariant.copy(alpha = 0.34f),
            colors.surfaceVariant.copy(alpha = 0.22f)
        )
    )
    val borderBrush = if (neon) {
        Brush.linearGradient(listOf(NeonYellow.copy(alpha = 0.70f), NeonRed.copy(alpha = 0.55f)))
    } else {
        Brush.linearGradient(listOf(gold.copy(alpha = 0.60f), primary.copy(alpha = 0.35f)))
    }

    val proPill: @Composable () -> Unit = {
        Row(
            modifier = Modifier
                .height(22.dp)
                .clip(if (neon) neonChipShape() else neonShape(999.dp))
                .background(if (neon) Brush.horizontalGradient(listOf(NeonYellow, NeonYellow))
                    else Brush.horizontalGradient(listOf(Color(0xFFF6D06B), Color(0xFFD99A2B))))
                .padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                imageVector = Icons.Rounded.Star,
                contentDescription = null,
                modifier = Modifier.size(12.dp),
                tint = Color(0xFF2A1A00)
            )
            Spacer(Modifier.width(4.dp))
            Text(
                // Brand label; the price rides along so the button can stay short.
                text = if (price != null) "PRO · $price" else "PRO",
                style = MaterialTheme.typography.labelSmall,
                fontWeight = FontWeight.Black,
                letterSpacing = 1.sp,
                color = Color(0xFF2A1A00),
                maxLines = 1,
                softWrap = false
            )
        }
    }
    val iconBox: @Composable (Dp, Dp) -> Unit = { boxSize, iconSize ->
        Box(
            modifier = Modifier
                .size(boxSize)
                // The gold app icon brings its own round badge, so it gets no backing tile.
                .then(
                    if (variant.image == null) {
                        Modifier.clip(neonShape(12.dp)).background(Brush.linearGradient(listOf(primary.copy(alpha = 0.38f), primary.copy(alpha = 0.10f))))
                    } else {
                        Modifier
                    }
                ),
            contentAlignment = Alignment.Center
        ) {
            val image = variant.image
            if (image != null) {
                // The gold Pro launcher icon: exactly what the purchase turns the app icon into.
                Image(
                    painter = painterResource(image),
                    contentDescription = null,
                    modifier = Modifier.fillMaxSize(),
                    contentScale = ContentScale.Fit
                )
            } else {
                Icon(
                    imageVector = variant.icon,
                    contentDescription = null,
                    modifier = Modifier.size(iconSize),
                    tint = primary
                )
            }
        }
    }
    val buyButton: @Composable () -> Unit = {
        Button(
            modifier = Modifier.heightIn(min = 38.dp),
            shape = neonShape(16.dp),
            contentPadding = PaddingValues(horizontal = 14.dp, vertical = 6.dp),
            enabled = !state.isPurchaseInProgress,
            onClick = {
                ProCardAnswer.atMs = System.currentTimeMillis()
                AppAnalytics.logProPromoAction(variant.id, "get_pro", preferences.proPromoDismissStreak(variant.id))
                preferences.resetProPromoDismissStreak(variant.id)
                context.findActivity()?.let { manager.purchase(it, ProPurchaseTier.BASE, "promo_" + variant.id) }
            }
        ) {
            Icon(
                imageVector = Icons.Rounded.Star,
                contentDescription = null,
                modifier = Modifier.size(16.dp)
            )
            Spacer(Modifier.width(6.dp))
            Text(
                text = stringResource(R.string.settings_pro_buy),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
    val closeButton: @Composable () -> Unit = {
        IconButton(
            onClick = {
                ProCardAnswer.atMs = System.currentTimeMillis()
                val streak = preferences.proPromoDismissStreak(variant.id) + 1
                AppAnalytics.logProPromoAction(variant.id, "dismiss", streak)
                preferences.hideProPromo(
                    variant.id,
                    streak,
                    System.currentTimeMillis() + ProReminderPolicy.cardIntervalMs(streak)
                )
            },
            modifier = Modifier.size(28.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.Close,
                contentDescription = stringResource(R.string.pro_promo_hide),
                modifier = Modifier.size(18.dp),
                tint = colors.onSurfaceVariant
            )
        }
    }

    Surface(
        modifier = modifier
            // The pages beside the open tab are made ahead of a swipe: a card there has not been seen by anyone.
            .onVisibilityChanged(minDurationMs = 500, minFractionVisible = 0.5f) { visible ->
                if (visible && ProPromoImpressionThrottle.shared.shouldLog(variant.id, SystemClock.elapsedRealtime())) {
                    AppAnalytics.logProPromoImpression(variant.id)
                }
            }
            .fillMaxWidth()
            .neonCornerAccent(NeonYellow, markSize = 10.dp, bracket = true),
        shape = shape,
        color = Color.Transparent,
        border = BorderStroke(1.dp, borderBrush)
    ) {
        Box(
            modifier = Modifier
                .clip(shape)
                .then(
                    if (onLearnMore != null) {
                        Modifier.focusFrame(shape).clickable(role = Role.Button) {
                            AppAnalytics.logProPromoAction(variant.id, "learn_more", preferences.proPromoDismissStreak(variant.id))
                            onLearnMore()
                        }
                    }
                    else Modifier
                )
                .background(backgroundBrush, shape)
        ) {
            BoxWithConstraints(modifier = Modifier.fillMaxWidth()) {
                if (maxWidth >= 640.dp) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        iconBox(44.dp, 24.dp)
                        Spacer(Modifier.width(14.dp))
                        Column(modifier = Modifier.weight(1f)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                proPill()
                                Spacer(Modifier.width(10.dp))
                                Text(
                                    text = stringResource(variant.title).let { if (neon) it.uppercase() else it },
                                    style = MaterialTheme.typography.titleMedium,
                                    fontWeight = FontWeight.Bold,
                                    color = colors.onSurface,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                            }
                            Spacer(Modifier.height(2.dp))
                            Text(
                                text = stringResource(variant.body),
                                style = MaterialTheme.typography.bodyMedium,
                                color = colors.onSurfaceVariant,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                        Spacer(Modifier.width(16.dp))
                        buyButton()
                        Spacer(Modifier.width(4.dp))
                        closeButton()
                    }
                } else {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 14.dp, vertical = 12.dp)
                    ) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            iconBox(40.dp, 22.dp)
                            Spacer(Modifier.width(12.dp))
                            Text(
                                text = stringResource(variant.title).let { if (neon) it.uppercase() else it },
                                modifier = Modifier.weight(1f),
                                style = MaterialTheme.typography.titleSmall,
                                fontWeight = FontWeight.Bold,
                                color = colors.onSurface,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis
                            )
                            Spacer(Modifier.width(4.dp))
                            closeButton()
                        }
                        Spacer(Modifier.height(10.dp))
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            proPill()
                            Spacer(Modifier.weight(1f))
                            buyButton()
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun ProReminderDialog(
    variant: ProPromoVariant,
    price: String?,
    isProductLoading: Boolean,
    purchaseInProgress: Boolean,
    onGetPro: () -> Unit,
    onLater: () -> Unit
) {
    AppAlertDialog(
        onDismissRequest = onLater,
        showEyebrow = false,
        showIconContainer = false,
        icon = {
            Image(
                painter = painterResource(R.drawable.ic_drawer_app_pro),
                contentDescription = null,
                modifier = Modifier.fillMaxSize(),
                contentScale = ContentScale.Fit
            )
        },
        title = { Text(text = stringResource(R.string.pro_reminder_title)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                // One part of Pro, another each time, told in full above what the whole of it is.
                variant.details?.let { details ->
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(
                            text = stringResource(variant.title),
                            style = MaterialTheme.typography.titleSmall,
                            color = MaterialTheme.colorScheme.onSurface
                        )
                        Text(
                            text = stringResource(details),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                Text(
                    text = stringResource(R.string.pro_reminder_body),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Text(
                    text = price ?: if (isProductLoading) stringResource(R.string.pro_price_loading) else "",
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.primary
                )
            }
        },
        confirmButton = {
            Button(
                shape = neonButtonShape(),
                onClick = onGetPro,
                enabled = !purchaseInProgress && !isProductLoading
            ) {
                Text(
                    text = stringResource(R.string.settings_pro_buy)
                )
            }
        },
        dismissButton = {
            TextButton(onClick = onLater) {
                Text(text = stringResource(R.string.pro_reminder_later))
            }
        }
    )
}

/** A shorter absence is a look at another app or at the shop, not a game. */
private const val AWAY_MS = 60_000L

@Composable
fun ProReminderHost(isHomeVisible: Boolean) {
    val context = LocalContext.current
    val manager = remember(context) { ProPurchaseManager.getInstance(context.applicationContext) }
    val preferences = remember(context) { AppPreferences(context.applicationContext) }
    val state by manager.state.collectAsState()
    var showDialog by remember { mutableStateOf(false) }
    // A game runs in an activity of its own: the library stays, and the app comes back to it.
    var comebacks by remember { mutableIntStateOf(0) }
    var leftAtMs by remember { mutableLongStateOf(0L) }
    LifecycleStartEffect(Unit) {
        if (leftAtMs > 0L && SystemClock.elapsedRealtime() - leftAtMs >= AWAY_MS) comebacks++
        onStopOrDispose { leftAtMs = SystemClock.elapsedRealtime() }
    }

    var homeSeen by remember { mutableStateOf(false) }
    var variant by remember { mutableStateOf(ProPromoVariant.LIBRARY) }

    LaunchedEffect(isHomeVisible, comebacks) {
        if (!isHomeVisible) return@LaunchedEffect
        val cameBack = homeSeen
        homeSeen = true
        delay(1500)
        // The one-time welcome dialog owns the first Pro pitch.
        if (!preferences.welcomeDialogShown) return@LaunchedEffect
        val current = manager.state.value
        val now = System.currentTimeMillis()
        val lastShownAt = preferences.proReminderLastShownAtMs
        // Never shown yet, or the clock was set back: the pause starts now.
        if (lastShownAt == 0L || lastShownAt > now) {
            preferences.proReminderLastShownAtMs = now
            return@LaunchedEffect
        }
        val streak = preferences.proReminderDismissStreak
        val show = ProReminderPolicy.shouldShow(
            nowMs = now,
            lastShownAtMs = lastShownAt,
            dismissStreak = streak,
            isProUnlocked = current.isProUnlocked,
            canPurchase = current.isProductAvailable && current.productPrice != null,
            reviewAttemptAtMs = AndroidInAppReviewAttemptStore(context.applicationContext).readAttemptState().lastAttemptAtMs,
            cameBack = cameBack,
            cardAnsweredAtMs = ProCardAnswer.atMs
        )
        if (show) {
            preferences.proReminderLastShownAtMs = now
            AppAnalytics.logProReminderShown(streak)
            variant = ProReminderPolicy.variantFor(streak)
            showDialog = true
        }
    }

    if (showDialog && isHomeVisible && !state.isProUnlocked) {
        ProReminderDialog(
            variant = variant,
            price = state.productPrice,
            isProductLoading = state.isProductLoading,
            purchaseInProgress = state.isPurchaseInProgress,
            onGetPro = {
                showDialog = false
                AppAnalytics.logProReminderAction("get_pro", preferences.proReminderDismissStreak)
                preferences.proReminderDismissStreak = 0
                context.findActivity()?.let { manager.purchase(it, ProPurchaseTier.BASE, "reminder") }
            },
            onLater = {
                showDialog = false
                preferences.proReminderDismissStreak = preferences.proReminderDismissStreak + 1
                AppAnalytics.logProReminderAction("later", preferences.proReminderDismissStreak)
            }
        )
    }
}
