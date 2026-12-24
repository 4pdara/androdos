// SPDX-License-Identifier: Apache-2.0
package com.androdos.accountfixture;

import android.accounts.Account;
import android.accounts.AccountAuthenticatorResponse;
import android.accounts.AccountManager;
import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.HashMap;
import java.util.Map;

/**
 * The sign-in screen, in the system app's own process and window: a button
 * that covers the window's lower half. It signs in, and lets the app that
 * asked see the account.
 */
public class SignInActivity extends Activity {
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (getIntent().getBooleanExtra("fails", false)) {
            throw new IllegalStateException("the sign-in screen that fails");
        }
        final String caller = getIntent().getStringExtra("caller");
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.WHITE);
        TextView title = new TextView(this);
        title.setText("Sign in for " + caller + " started by " + getCallingPackage());
        title.setTextColor(Color.BLACK);
        root.addView(title, new LinearLayout.LayoutParams(-1, 0, 1));
        Button button = new Button(this);
        button.setText("Sign in");
        button.setBackgroundColor(0xFFFF00FF);
        root.addView(button, new LinearLayout.LayoutParams(-1, 0, 1));
        button.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View view) {
                signIn(caller);
            }
        });
        setContentView(root);
    }

    private void signIn(String caller) {
        Account account = new Account("someone@example.invalid", Tokens.TYPE);
        Map<String, Integer> visibility = new HashMap<>();
        visibility.put(caller, AccountManager.VISIBILITY_VISIBLE);
        Bundle data = new Bundle();
        data.putString("secret", "for the authenticator only");
        boolean added = AccountManager.get(this).addAccountExplicitly(account, "password", data, visibility);
        Bundle result = new Bundle();
        result.putString(AccountManager.KEY_ACCOUNT_NAME, account.name);
        result.putString(AccountManager.KEY_ACCOUNT_TYPE, account.type);
        result.putString("detail", "added=" + added + " caller=" + caller + " calling=" + getCallingPackage());
        AccountAuthenticatorResponse response = getIntent().getParcelableExtra(AccountManager.KEY_ACCOUNT_AUTHENTICATOR_RESPONSE);
        if (response != null) {
            response.onResult(result);
        }
        setResult(RESULT_OK);
        finish();
    }
}
