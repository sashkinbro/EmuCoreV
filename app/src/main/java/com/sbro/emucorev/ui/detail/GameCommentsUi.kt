// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.detail

import com.sbro.emucorev.ui.common.tvFocusFrame
import com.sbro.emucorev.ui.common.focusFrame
import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.text.format.DateFormat
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.Login
import androidx.compose.material.icons.automirrored.rounded.Send
import androidx.compose.material.icons.automirrored.rounded.StarHalf
import androidx.compose.material.icons.rounded.AccountCircle
import androidx.compose.material.icons.rounded.Email
import androidx.compose.material.icons.rounded.Forum
import androidx.compose.material.icons.rounded.Person
import androidx.compose.material.icons.rounded.Smartphone
import androidx.compose.material.icons.rounded.Star
import androidx.compose.material.icons.rounded.StarOutline
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.material3.ripple
import com.sbro.emucorev.R
import com.sbro.emucorev.data.CommentRatingSummary
import com.sbro.emucorev.data.GameComment
import com.sbro.emucorev.ui.common.UrlImage
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import androidx.compose.foundation.text.input.TextFieldState
import androidx.compose.foundation.text.input.TextObfuscationMode
import androidx.compose.material3.OutlinedSecureTextField
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.TextButton
import java.util.Date
import java.util.Locale

private val StarColor = Color(0xFFFFC857)
private const val COMMENT_MAX_LENGTH = 800

/** Name shown for a comment author; an e-mail address is never shown in public. */
internal fun publicCommentName(raw: String): String {
    val trimmed = raw.trim()
    return if ('@' in trimmed) trimmed.substringBefore('@').trim() else trimmed
}

@Composable
internal fun GameCommentsSection(
    comments: List<GameComment>,
    ratingSummary: CommentRatingSummary?,
    isLoading: Boolean,
    loadFailed: Boolean,
    signedIn: Boolean,
    isSubmitting: Boolean,
    submitError: String?,
    onSubmit: (Int, String) -> Unit,
    onClearSubmitError: () -> Unit,
    onSignInClick: () -> Unit
) {
    var visibleCount by remember(comments) { mutableIntStateOf(minOf(3, comments.size)) }
    val visibleComments = comments.take(visibleCount)

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(20.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 1.dp
    ) {
        Column(
            modifier = Modifier.padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Icon(
                    imageVector = Icons.Rounded.Forum,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(22.dp)
                )
                Text(
                    text = stringResource(R.string.detail_comments),
                    style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.weight(1f)
                )
            }

            if (ratingSummary != null && ratingSummary.count > 0) {
                RatingSummaryRow(summary = ratingSummary)
            }

            if (signedIn) {
                CommentComposer(
                    isSubmitting = isSubmitting,
                    submitError = submitError,
                    onSubmit = onSubmit,
                    onClearSubmitError = onClearSubmitError
                )
            } else {
                SignInPrompt(onSignInClick = onSignInClick)
            }

            when {
                isLoading -> {
                    repeat(2) {
                        Box(
                            modifier = Modifier
                                .fillMaxWidth()
                                .height(96.dp)
                                .clip(neonShape(18.dp))
                                .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.35f))
                        )
                    }
                }

                loadFailed -> Text(
                    text = stringResource(R.string.detail_comments_error),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )

                comments.isEmpty() -> Text(
                    text = stringResource(R.string.detail_comments_empty),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )

                else -> {
                    visibleComments.forEach { comment ->
                        CommentCard(comment = comment)
                    }
                    if (visibleCount < comments.size) {
                        TextButton(
                            onClick = { visibleCount = minOf(visibleCount + 3, comments.size) },
                            contentPadding = PaddingValues(horizontal = 4.dp)
                        ) {
                            Text(text = stringResource(R.string.detail_comments_load_more))
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun RatingSummaryRow(summary: CommentRatingSummary) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(18.dp),
        color = StarColor.copy(alpha = 0.08f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Text(
                text = String.format(Locale.getDefault(), "%.1f", summary.average),
                style = MaterialTheme.typography.headlineMedium.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurface
            )
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    text = stringResource(R.string.detail_comments_players_rating),
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.onSurface
                )
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    StarRow(value = summary.average, starSize = 16.dp)
                    Text(
                        text = stringResource(R.string.detail_comments_rating_count, summary.count.toInt()),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
        }
    }
}

@Composable
private fun SignInPrompt(onSignInClick: () -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.primary.copy(alpha = 0.08f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.AccountCircle,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(28.dp)
            )
            Text(
                text = stringResource(R.string.detail_comments_sign_in_hint),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.weight(1f)
            )
            Button(shape = neonButtonShape(), onClick = onSignInClick) {
                Text(stringResource(R.string.profile_sign_in))
            }
        }
    }
}

@Composable
private fun CommentComposer(
    isSubmitting: Boolean,
    submitError: String?,
    onSubmit: (Int, String) -> Unit,
    onClearSubmitError: () -> Unit
) {
    var rating by rememberSaveable { mutableIntStateOf(0) }
    var text by rememberSaveable { mutableStateOf("") }

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.24f)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Text(
                text = stringResource(R.string.detail_comments_your_rating),
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.onSurface
            )
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                RatingPicker(
                    rating = rating,
                    onRatingChange = {
                        rating = it
                        onClearSubmitError()
                    }
                )
                if (rating > 0) {
                    Text(
                        text = ratingLabel(rating),
                        style = MaterialTheme.typography.labelLarge,
                        color = StarColor
                    )
                }
            }
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it.take(COMMENT_MAX_LENGTH)
                    onClearSubmitError()
                },
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 104.dp),
                minLines = 3,
                maxLines = 6,
                shape = neonShape(16.dp),
                placeholder = {
                    Text(
                        text = stringResource(R.string.detail_comment_placeholder),
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                },
                supportingText = {
                    Text(
                        text = "${text.length}/$COMMENT_MAX_LENGTH",
                        modifier = Modifier.fillMaxWidth(),
                        textAlign = androidx.compose.ui.text.style.TextAlign.End
                    )
                }
            )
            submitError?.let { error ->
                Text(
                    text = error,
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.error
                )
            }
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                Button(
                    shape = neonButtonShape(),
                    enabled = !isSubmitting && rating > 0 && text.isNotBlank(),
                    onClick = {
                        onSubmit(rating, text)
                        text = ""
                        rating = 0
                    }
                ) {
                    if (isSubmitting) {
                        CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
                    } else {
                        Icon(
                            imageVector = Icons.AutoMirrored.Rounded.Send,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp)
                        )
                    }
                    Spacer(Modifier.width(8.dp))
                    Text(stringResource(R.string.detail_comment_post))
                }
            }
        }
    }
}

@Composable
private fun RatingPicker(rating: Int, onRatingChange: (Int) -> Unit) {
    Row(horizontalArrangement = Arrangement.spacedBy(2.dp)) {
        repeat(5) { index ->
            val value = index + 1
            val filled = value <= rating
            val scale by animateFloatAsState(
                targetValue = if (value == rating) 1.18f else 1f,
                animationSpec = spring(dampingRatio = 0.45f, stiffness = 500f),
                label = "starScale"
            )
            val label = ratingLabel(value)
            Box(
                modifier = Modifier
                    .size(44.dp)
                    .clip(CircleShape)
                    .focusFrame(CircleShape)
                    .tvFocusFrame(CircleShape)
                    .clickable(
                        interactionSource = remember { MutableInteractionSource() },
                        indication = ripple(bounded = false, radius = 22.dp)
                    ) { onRatingChange(value) }
                    .semantics {
                        role = Role.RadioButton
                        selected = value == rating
                        contentDescription = "$value ★ $label"
                    },
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = if (filled) Icons.Rounded.Star else Icons.Rounded.StarOutline,
                    contentDescription = null,
                    tint = if (filled) StarColor else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.6f),
                    modifier = Modifier
                        .size(32.dp)
                        .scale(scale)
                )
            }
        }
    }
}

@Composable
private fun ratingLabel(value: Int): String = stringResource(
    when (value) {
        1 -> R.string.detail_comments_rating_1
        2 -> R.string.detail_comments_rating_2
        3 -> R.string.detail_comments_rating_3
        4 -> R.string.detail_comments_rating_4
        else -> R.string.detail_comments_rating_5
    }
)

@Composable
private fun StarRow(value: Double, starSize: androidx.compose.ui.unit.Dp) {
    Row(horizontalArrangement = Arrangement.spacedBy(1.dp)) {
        repeat(5) { index ->
            val fill = value - index
            val icon: ImageVector = when {
                fill >= 0.75 -> Icons.Rounded.Star
                fill >= 0.25 -> Icons.AutoMirrored.Rounded.StarHalf
                else -> Icons.Rounded.StarOutline
            }
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = if (fill >= 0.25) StarColor else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
                modifier = Modifier.size(starSize)
            )
        }
    }
}

@Composable
private fun CommentCard(comment: GameComment) {
    val displayName = publicCommentName(comment.displayName)
        .ifBlank { stringResource(R.string.detail_comment_unknown_user) }
    val initials = remember(displayName) {
        displayName
            .split(" ")
            .filter { it.isNotBlank() }
            .take(2)
            .joinToString("") { it.first().uppercase() }
            .ifBlank { "P" }
    }
    val device = remember(comment) {
        listOf(comment.deviceTitle, comment.deviceSpecs).filter { it.isNotBlank() }.joinToString(" • ")
    }

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.28f)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Box(
                    modifier = Modifier
                        .size(40.dp)
                        .clip(CircleShape)
                        .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)),
                    contentAlignment = Alignment.Center
                ) {
                    if (comment.photoURL.isBlank()) {
                        Text(
                            text = initials,
                            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                            color = MaterialTheme.colorScheme.primary
                        )
                    } else {
                        UrlImage(
                            imageUrl = comment.photoURL,
                            contentDescription = displayName,
                            fallbackLabel = initials,
                            modifier = Modifier.matchParentSize(),
                            contentScale = ContentScale.Crop
                        )
                    }
                }
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(2.dp)
                ) {
                    Text(
                        text = displayName,
                        style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.SemiBold),
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    comment.createdAt?.let { createdAt ->
                        Text(
                            text = rememberFormattedCommentDate(createdAt),
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                RatingBadge(rating = comment.rating)
            }

            Text(
                text = comment.text,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface
            )

            if (device.isNotBlank()) {
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f))
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Smartphone,
                        contentDescription = stringResource(R.string.detail_comment_device),
                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.size(14.dp)
                    )
                    Text(
                        text = device,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
        }
    }
}

@Composable
private fun RatingBadge(rating: Int) {
    Surface(
        shape = neonShape(12.dp),
        color = StarColor.copy(alpha = 0.14f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.Star,
                contentDescription = null,
                tint = StarColor,
                modifier = Modifier.size(16.dp)
            )
            Text(
                text = rating.coerceIn(1, 5).toString(),
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurface
            )
        }
    }
}

@Composable
private fun rememberFormattedCommentDate(date: Date): String {
    val context = LocalContext.current
    return remember(date, context) {
        DateFormat.getMediumDateFormat(context).format(date)
    }
}

/** Sign-in right on the game page, so a player can comment without leaving it. */
@Composable
internal fun CommentSignInDialog(
    isLoading: Boolean,
    onDismiss: () -> Unit,
    onSignIn: (String, String) -> Unit,
    onCreateAccount: (String, String, String) -> Unit,
    onResetPassword: (String) -> Unit,
    onGoogleSignIn: (Activity) -> Unit
) {
    val context = LocalContext.current
    var email by rememberSaveable { mutableStateOf("") }
    // The password is never put into saved instance state.
    val passwordState = remember { TextFieldState() }
    val password = passwordState.text.toString()
    var displayName by rememberSaveable { mutableStateOf("") }
    var createMode by rememberSaveable { mutableStateOf(false) }
    var withGoogle by rememberSaveable { mutableStateOf(false) }

    SettingsStyledDialog(
        title = stringResource(R.string.profile_auth_title),
        eyebrow = stringResource(R.string.detail_comments),
        icon = Icons.Rounded.AccountCircle,
        onDismissRequest = onDismiss
    ) {
        Text(
            text = stringResource(R.string.detail_comments_sign_in_hint),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        OutlinedButton(
            shape = neonButtonShape(),
            enabled = !isLoading,
            onClick = {
                withGoogle = true
                context.findHostActivity()?.let(onGoogleSignIn)
            },
            modifier = Modifier.fillMaxWidth()
        ) {
            if (isLoading && withGoogle) {
                CircularProgressIndicator(modifier = Modifier.size(24.dp).padding(3.dp), strokeWidth = 2.dp)
            } else {
                Icon(Icons.Rounded.AccountCircle, contentDescription = null)
            }
            Spacer(Modifier.width(8.dp))
            Text(stringResource(R.string.profile_google_sign_in))
        }
        AnimatedVisibility(
            visible = createMode,
            enter = fadeIn() + expandVertically(),
            exit = fadeOut() + shrinkVertically()
        ) {
            OutlinedTextField(
                value = displayName,
                onValueChange = { displayName = it },
                modifier = Modifier.fillMaxWidth(),
                singleLine = true,
                shape = neonShape(20.dp),
                label = { Text(stringResource(R.string.profile_display_name)) },
                leadingIcon = { Icon(Icons.Rounded.Person, contentDescription = null) }
            )
        }
        OutlinedTextField(
            value = email,
            onValueChange = { email = it },
            modifier = Modifier.fillMaxWidth(),
            singleLine = true,
            shape = neonShape(20.dp),
            label = { Text(stringResource(R.string.profile_email)) },
            leadingIcon = { Icon(Icons.Rounded.Email, contentDescription = null) }
        )
        OutlinedSecureTextField(
            state = passwordState,
            textObfuscationMode = TextObfuscationMode.Hidden,
            modifier = Modifier.fillMaxWidth(),
            shape = neonShape(20.dp),
            label = { Text(stringResource(R.string.profile_password)) },
            leadingIcon = { Icon(Icons.AutoMirrored.Rounded.Login, contentDescription = null) }
        )
        Button(
            shape = neonButtonShape(),
            enabled = !isLoading && email.isNotBlank() && password.isNotBlank(),
            onClick = {
                withGoogle = false
                if (createMode) onCreateAccount(email, password, displayName) else onSignIn(email, password)
            },
            modifier = Modifier.fillMaxWidth()
        ) {
            if (isLoading && !withGoogle) {
                CircularProgressIndicator(modifier = Modifier.size(18.dp), strokeWidth = 2.dp)
                Spacer(Modifier.width(10.dp))
            }
            Text(stringResource(if (createMode) R.string.profile_create_account else R.string.profile_sign_in))
        }
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            TextButton(onClick = { createMode = !createMode }) {
                Text(stringResource(if (createMode) R.string.profile_have_account else R.string.profile_need_account))
            }
            TextButton(enabled = email.isNotBlank() && !isLoading, onClick = { onResetPassword(email) }) {
                Text(stringResource(R.string.profile_reset_password))
            }
        }
        OutlinedButton(
            shape = neonButtonShape(),
            onClick = onDismiss,
            modifier = Modifier.fillMaxWidth()
        ) {
            Text(stringResource(R.string.close))
        }
    }
}

private fun Context.findHostActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findHostActivity()
    else -> null
}
