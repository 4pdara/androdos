// SPDX-License-Identifier: Apache-2.0
package com.androdos.adsfixture;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

import com.google.android.gms.ads.AdError;
import com.google.android.gms.ads.AdListener;
import com.google.android.gms.ads.AdRequest;
import com.google.android.gms.ads.AdSize;
import com.google.android.gms.ads.AdView;
import com.google.android.gms.ads.FullScreenContentCallback;
import com.google.android.gms.ads.LoadAdError;
import com.google.android.gms.ads.MobileAds;
import com.google.android.gms.ads.appopen.AppOpenAd;
import com.google.android.gms.ads.interstitial.InterstitialAd;
import com.google.android.gms.ads.interstitial.InterstitialAdLoadCallback;
import com.google.android.gms.ads.rewarded.RewardedAd;
import com.google.android.gms.ads.rewarded.RewardedAdLoadCallback;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Set;

/**
 * An app with ads (docs/ADS.md): Google's library with Google's test ads, one
 * of each kind. What the library tells the app goes to files/ads.txt, a line
 * each; the app itself goes on whatever it hears. The interstitial is shown
 * when it came, and "done" is written once each kind has answered.
 */
public final class AdsActivity extends Activity {
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Set<String> answers = new HashSet<>();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        new File(getFilesDir(), "ads.txt").delete();
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_HORIZONTAL);
        TextView title = new TextView(this);
        title.setText("AndroDos ads fixture");
        title.setTextSize(22);
        page.addView(title);
        AdView banner = new AdView(this);
        banner.setAdSize(AdSize.BANNER);
        banner.setAdUnitId("ca-app-pub-3940256099942544/6300978111");
        page.addView(banner);
        setContentView(page);
        write("started");
        // Not from the main thread, as Google advises; the ads are asked for whatever becomes of it.
        new Thread(() -> MobileAds.initialize(this, status -> write("initialized"))).start();
        AdRequest request = new AdRequest.Builder().build();
        banner.setAdListener(new AdListener() {
            @Override public void onAdLoaded() { answered("banner", null); }
            @Override public void onAdFailedToLoad(LoadAdError error) { answered("banner", error); }
        });
        banner.loadAd(request);
        AppOpenAd.load(this, "ca-app-pub-3940256099942544/9257395921", request, new AppOpenAd.AppOpenAdLoadCallback() {
            @Override public void onAdLoaded(AppOpenAd ad) { answered("app_open", null); }
            @Override public void onAdFailedToLoad(LoadAdError error) { answered("app_open", error); }
        });
        RewardedAd.load(this, "ca-app-pub-3940256099942544/5224354917", request, new RewardedAdLoadCallback() {
            @Override public void onAdLoaded(RewardedAd ad) { answered("rewarded", null); }
            @Override public void onAdFailedToLoad(LoadAdError error) { answered("rewarded", error); }
        });
        InterstitialAd.load(this, "ca-app-pub-3940256099942544/1033173712", request, new InterstitialAdLoadCallback() {
            @Override public void onAdLoaded(InterstitialAd ad) {
                ad.setFullScreenContentCallback(new FullScreenContentCallback() {
                    @Override public void onAdShowedFullScreenContent() { write("interstitial shown"); }
                    @Override public void onAdDismissedFullScreenContent() { write("interstitial closed"); }
                    @Override public void onAdFailedToShowFullScreenContent(AdError error) { write("interstitial not shown " + error.getCode()); }
                });
                answered("interstitial", null);
                main.postDelayed(() -> ad.show(AdsActivity.this), 5000);  // the banner is photographed first
            }
            @Override public void onAdFailedToLoad(LoadAdError error) { answered("interstitial", error); }
        });
        tick(0);
    }

    /** The main thread goes on: a line every ten seconds. */
    private void tick(int number) {
        write("alive " + number);
        main.postDelayed(() -> tick(number + 1), 10000);
    }

    private void answered(String kind, AdError error) {
        write(kind + (error == null ? " loaded" : " failed " + error.getCode()));
        // The banner may answer again: it renews itself.
        if (answers.add(kind) && answers.size() == 4) {
            write("done");
        }
    }

    private synchronized void write(String line) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "ads.txt"), true)) {
            out.write((line + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }
}
